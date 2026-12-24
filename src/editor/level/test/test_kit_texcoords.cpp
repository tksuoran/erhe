#include "kit_shape_test_support.hpp"

#include "level/kit_geometry.hpp"
#include "level/kit_mesh_builder.hpp"
#include "level/kit_shape.hpp"
#include "level/kit_shape_checks.hpp"

#include "erhe_geometry/geometry.hpp"

#include <fmt/format.h>
#include <geogram/mesh/mesh.h>
#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using editor::Kit_mesh_builder;
using editor::Kit_normal_style;
using editor::Kit_shape_definition;
using editor::Kit_texcoord_report;
using editor::Kit_texture_kind;
using namespace editor::kit_test;

// A unit quad in the plane z = 0 from x0, wound counter-clockwise seen from +z, with one texture coordinate per corner.
void add_quad_at(
    Kit_mesh_builder&                    builder,
    const float                          x0,
    const std::array<glm::vec2, 4>&      params,
    const uint32_t                       shared_a = UINT32_MAX,
    const uint32_t                       shared_b = UINT32_MAX
)
{
    // shared_a, shared_b are the vertices at x0, y = 0 and 1 of a quad already added.
    const uint32_t v0 = (shared_a != UINT32_MAX) ? shared_a : builder.add_vertex(glm::vec3{x0, 0.0f, 0.0f});
    const uint32_t v3 = (shared_b != UINT32_MAX) ? shared_b : builder.add_vertex(glm::vec3{x0, 1.0f, 0.0f});
    const uint32_t v1 = builder.add_vertex(glm::vec3{x0 + 1.0f, 0.0f, 0.0f});
    const uint32_t v2 = builder.add_vertex(glm::vec3{x0 + 1.0f, 1.0f, 0.0f});
    builder.add_quad(v0, v1, v2, v3);
    builder.set_facet_params(params);
}

auto unit_params(const float x0, const float scale = 1.0f) -> std::array<glm::vec2, 4>
{
    return {glm::vec2{x0, 0.0f} * scale, glm::vec2{x0 + 1.0f, 0.0f} * scale, glm::vec2{x0 + 1.0f, -1.0f} * scale, glm::vec2{x0, -1.0f} * scale};
}

auto make_quad(const std::array<glm::vec2, 4>& params, const Kit_texture_kind kind) -> std::unique_ptr<GEO::Mesh>
{
    Kit_mesh_builder builder;
    builder.set_texture_kind(kind);
    add_quad_at(builder, 0.0f, params);
    std::unique_ptr<GEO::Mesh> mesh = std::make_unique<GEO::Mesh>(3, true);
    builder.write(*mesh);
    return mesh;
}

auto check(const GEO::Mesh& mesh) -> Kit_texcoord_report
{
    return editor::check_kit_texcoords(mesh, 80.0f);
}

} // anonymous namespace

TEST(Kit_texcoords, k1_missing_coordinate_fails)
{
    std::unique_ptr<GEO::Mesh> good = make_quad(unit_params(0.0f), Kit_texture_kind::metric);
    EXPECT_EQ(check(*good).missing, 0u);

    Kit_mesh_builder builder;
    const uint32_t a = builder.add_vertex(glm::vec3{0.0f, 0.0f, 0.0f});
    const uint32_t b = builder.add_vertex(glm::vec3{1.0f, 0.0f, 0.0f});
    const uint32_t c = builder.add_vertex(glm::vec3{0.0f, 1.0f, 0.0f});
    builder.add_triangle(a, b, c);
    GEO::Mesh bad{3, true};
    builder.write(bad);
    const Kit_texcoord_report report = check(bad);
    EXPECT_EQ(report.missing, 3u);
    EXPECT_FALSE(report.is_valid());
}

TEST(Kit_texcoords, k2_zero_area_fails)
{
    EXPECT_EQ(check(*make_quad(unit_params(0.0f), Kit_texture_kind::metric)).zero_area, 0u);
    const std::array<glm::vec2, 4> line{glm::vec2{0.0f, 0.0f}, glm::vec2{1.0f, 0.0f}, glm::vec2{2.0f, 0.0f}, glm::vec2{3.0f, 0.0f}};
    const Kit_texcoord_report report = check(*make_quad(line, Kit_texture_kind::fitted));
    EXPECT_EQ(report.zero_area, 1u);
    EXPECT_EQ(report.mirrored, 0u);
    const std::array<glm::vec2, 4> point{};
    EXPECT_EQ(check(*make_quad(point, Kit_texture_kind::fitted)).zero_area, 1u);
}

TEST(Kit_texcoords, k3_mirrored_fails)
{
    EXPECT_EQ(check(*make_quad(unit_params(0.0f), Kit_texture_kind::metric)).mirrored, 0u);
    // u runs against the winding's right: the image reads mirrored from outside.
    const std::array<glm::vec2, 4> flipped{glm::vec2{1.0f, 0.0f}, glm::vec2{0.0f, 0.0f}, glm::vec2{0.0f, -1.0f}, glm::vec2{1.0f, -1.0f}};
    EXPECT_EQ(check(*make_quad(flipped, Kit_texture_kind::fitted)).mirrored, 1u);
}

TEST(Kit_texcoords, k4_density_by_kind)
{
    // Planar: within 0.1 % of one metre per tile.
    EXPECT_EQ(check(*make_quad(unit_params(0.0f), Kit_texture_kind::planar)).density, 0u);
    EXPECT_EQ(check(*make_quad(unit_params(0.0f, 1.0005f), Kit_texture_kind::planar)).density, 0u);
    EXPECT_EQ(check(*make_quad(unit_params(0.0f, 1.01f), Kit_texture_kind::planar)).density, 1u);
    // Metric: within the factor 1.5, either axis.
    EXPECT_EQ(check(*make_quad(unit_params(0.0f, 1.4f), Kit_texture_kind::metric)).density, 0u);
    EXPECT_EQ(check(*make_quad(unit_params(0.0f, 1.0f / 1.4f), Kit_texture_kind::metric)).density, 0u);
    EXPECT_EQ(check(*make_quad(unit_params(0.0f, 2.0f), Kit_texture_kind::metric)).density, 1u);
    // 0.5 m per tile along v on the whole facet: no facet of its component reaches the tile along v.
    const std::array<glm::vec2, 4> stretched_v{glm::vec2{0.0f, 0.0f}, glm::vec2{1.0f, 0.0f}, glm::vec2{1.0f, -2.0f}, glm::vec2{0.0f, -2.0f}};
    EXPECT_EQ(check(*make_quad(stretched_v, Kit_texture_kind::metric)).density, 1u);
    const std::array<glm::vec2, 4> stretched_u{glm::vec2{0.0f, 0.0f}, glm::vec2{2.0f, 0.0f}, glm::vec2{2.0f, -1.0f}, glm::vec2{0.0f, -1.0f}};
    EXPECT_EQ(check(*make_quad(stretched_u, Kit_texture_kind::metric)).density, 1u);
    // Extreme: stretch beyond the factor 4 (5 m per tile), counted in both; density beyond it is no extreme stretch.
    const Kit_texcoord_report extreme = check(*make_quad(unit_params(0.0f, 0.2f), Kit_texture_kind::metric));
    EXPECT_EQ(extreme.extreme_stretch, 1u);
    EXPECT_EQ(extreme.density, 1u);
    EXPECT_EQ(check(*make_quad(unit_params(0.0f, 0.5f), Kit_texture_kind::metric)).extreme_stretch, 0u);
    const Kit_texcoord_report dense = check(*make_quad(unit_params(0.0f, 5.0f), Kit_texture_kind::metric));
    EXPECT_EQ(dense.extreme_stretch, 0u);
    EXPECT_EQ(dense.density, 1u);
    // Fitted: skipped.
    const Kit_texcoord_report fitted = check(*make_quad(unit_params(0.0f, 100.0f), Kit_texture_kind::fitted));
    EXPECT_EQ(fitted.density, 0u);
    EXPECT_EQ(fitted.extreme_stretch, 0u);
}

namespace {

// A quad of the given corners in the plane z = 0, counter-clockwise seen from +z, with the given coordinates.
auto make_shaped_quad(const std::array<glm::vec3, 4>& positions, const std::array<glm::vec2, 4>& params, const Kit_texture_kind kind) -> std::unique_ptr<GEO::Mesh>
{
    Kit_mesh_builder builder;
    builder.set_texture_kind(kind);
    const uint32_t v0 = builder.add_vertex(positions[0]);
    const uint32_t v1 = builder.add_vertex(positions[1]);
    const uint32_t v2 = builder.add_vertex(positions[2]);
    const uint32_t v3 = builder.add_vertex(positions[3]);
    builder.add_quad(v0, v1, v2, v3);
    builder.set_facet_params(params);
    std::unique_ptr<GEO::Mesh> mesh = std::make_unique<GEO::Mesh>(3, true);
    builder.write(*mesh);
    return mesh;
}

} // anonymous namespace

TEST(Kit_texcoords, k4_taper_is_judged_at_the_widest_edge)
{
    // A trapezoid 1 m wide at the bottom and 0.5 m at the top, both edges one tile: metric at its widest, taper by 2.
    const std::array<glm::vec3, 4> trapezoid{glm::vec3{0.0f, 0.0f, 0.0f}, glm::vec3{1.0f, 0.0f, 0.0f}, glm::vec3{0.75f, 1.0f, 0.0f}, glm::vec3{0.25f, 1.0f, 0.0f}};
    const Kit_texcoord_report tapered = check(*make_shaped_quad(trapezoid, unit_params(0.0f), Kit_texture_kind::metric));
    EXPECT_EQ(tapered.density, 0u) << (tapered.problems.empty() ? std::string{} : tapered.problems.front());
    EXPECT_EQ(tapered.taper,   1u);
    // The same taper at a widest edge of 2 m per tile fails as density.
    const std::array<glm::vec3, 4> wide{trapezoid[0] * 2.0f, trapezoid[1] * 2.0f, trapezoid[2] * 2.0f, trapezoid[3] * 2.0f};
    const Kit_texcoord_report wide_report = check(*make_shaped_quad(wide, unit_params(0.0f), Kit_texture_kind::metric));
    EXPECT_EQ(wide_report.density, 1u);
    EXPECT_EQ(wide_report.taper,   1u);
    // A slight taper is no taper; a planar facet never counts taper but fails density.
    const std::array<glm::vec3, 4> slight{glm::vec3{0.0f, 0.0f, 0.0f}, glm::vec3{1.0f, 0.0f, 0.0f}, glm::vec3{0.95f, 1.0f, 0.0f}, glm::vec3{0.05f, 1.0f, 0.0f}};
    EXPECT_EQ(check(*make_shaped_quad(slight, unit_params(0.0f), Kit_texture_kind::metric)).taper, 0u);
    const Kit_texcoord_report planar = check(*make_shaped_quad(trapezoid, unit_params(0.0f), Kit_texture_kind::planar));
    EXPECT_EQ(planar.taper,   0u);
    EXPECT_EQ(planar.density, 1u);
}

TEST(Kit_texcoords, k4_denser_around_is_taper_only_beside_a_facet_at_the_tile)
{
    const auto rectangle = [](const float width, const float height) -> std::array<glm::vec3, 4> {
        return {glm::vec3{0.0f, 0.0f, 0.0f}, glm::vec3{width, 0.0f, 0.0f}, glm::vec3{width, height, 0.0f}, glm::vec3{0.0f, height, 0.0f}};
    };
    // A facet denser than the tile in one direction with no wider facet joined to it fails, along u or along v.
    const Kit_texcoord_report narrow = check(*make_shaped_quad(rectangle(0.5f, 1.0f), unit_params(0.0f), Kit_texture_kind::metric));
    EXPECT_EQ(narrow.density, 1u);
    EXPECT_EQ(narrow.taper,   0u);
    EXPECT_EQ(check(*make_shaped_quad(rectangle(1.0f, 0.5f), unit_params(0.0f), Kit_texture_kind::metric)).density, 1u);
    // Stretch (above the tile) fails; a lone facet denser at any ratio or in both directions fails.
    EXPECT_EQ(check(*make_shaped_quad(rectangle(2.0f, 1.0f), unit_params(0.0f), Kit_texture_kind::metric)).density, 1u);
    EXPECT_EQ(check(*make_shaped_quad(rectangle(0.2f, 1.0f), unit_params(0.0f), Kit_texture_kind::metric)).density, 1u);
    EXPECT_EQ(check(*make_shaped_quad(rectangle(0.5f, 0.5f), unit_params(0.0f), Kit_texture_kind::metric)).density, 1u);
    // A planar facet is unaffected.
    const Kit_texcoord_report planar = check(*make_shaped_quad(rectangle(0.5f, 1.0f), unit_params(0.0f), Kit_texture_kind::planar));
    EXPECT_EQ(planar.density, 1u);
    EXPECT_EQ(planar.taper,   0u);

    // U8: a ring of half the width above a tapering ring of the full width, one tile around each: the narrow ring is
    // taper where its coordinates continue the wide ring's, and fails where they break away from it.
    // top is the narrow ring's width, rise its height; both rings span one tile along v.
    const auto make_rings = [](const float jump, const float top = 0.5f, const float rise = 1.0f) -> std::unique_ptr<GEO::Mesh> {
        Kit_mesh_builder builder;
        const float    left  = 0.5f - (0.5f * top);
        const float    right = 0.5f + (0.5f * top);
        const uint32_t a = builder.add_vertex(glm::vec3{0.0f,  0.0f, 0.0f});
        const uint32_t b = builder.add_vertex(glm::vec3{1.0f,  0.0f, 0.0f});
        const uint32_t c = builder.add_vertex(glm::vec3{right, 1.0f, 0.0f});
        const uint32_t d = builder.add_vertex(glm::vec3{left,  1.0f, 0.0f});
        const uint32_t e = builder.add_vertex(glm::vec3{right, 1.0f + rise, 0.0f});
        const uint32_t f = builder.add_vertex(glm::vec3{left,  1.0f + rise, 0.0f});
        builder.add_quad(a, b, c, d);
        builder.set_facet_params(unit_params(0.0f));
        builder.add_quad(d, c, e, f);
        builder.set_facet_params(std::array<glm::vec2, 4>{
            glm::vec2{jump, -1.0f + jump}, glm::vec2{1.0f + jump, -1.0f + jump}, glm::vec2{1.0f + jump, -2.0f + jump}, glm::vec2{jump, -2.0f + jump}
        });
        std::unique_ptr<GEO::Mesh> mesh = std::make_unique<GEO::Mesh>(3, true);
        builder.write(*mesh);
        return mesh;
    };
    const Kit_texcoord_report joined = check(*make_rings(0.0f));
    EXPECT_EQ(joined.density, 0u) << (joined.problems.empty() ? std::string{} : joined.problems.front());
    EXPECT_EQ(joined.taper,   2u);
    const Kit_texcoord_report apart = check(*make_rings(0.3f));
    EXPECT_EQ(apart.density, 1u);
    EXPECT_GT(apart.discontinuous, 0u);
    // U11: a tip ring a tenth of the width, and one also a fifth of a tile high, is taper beside the wide ring.
    const Kit_texcoord_report tip = check(*make_rings(0.0f, 0.1f));
    EXPECT_EQ(tip.density, 0u) << (tip.problems.empty() ? std::string{} : tip.problems.front());
    EXPECT_EQ(tip.extreme_stretch, 0u);
    const Kit_texcoord_report flat_tip = check(*make_rings(0.0f, 0.1f, 0.2f));
    EXPECT_EQ(flat_tip.density, 0u) << (flat_tip.problems.empty() ? std::string{} : flat_tip.problems.front());
    EXPECT_EQ(flat_tip.taper,   2u);
}

TEST(Kit_texcoords, k5_fan_apex_is_a_pole)
{
    // A shallow open cone of three triangles around an apex at the middle of the base edges' u (T7).
    Kit_mesh_builder builder;
    const uint32_t apex = builder.add_vertex(glm::vec3{0.0f, 0.1f, 0.0f});
    std::array<uint32_t, 4> base{};
    for (std::size_t i = 0; i < 4; ++i) {
        const float angle = static_cast<float>(i) * 0.7f;
        base[i] = builder.add_vertex(glm::vec3{std::cos(angle), 0.0f, -std::sin(angle)});
    }
    for (std::size_t i = 0; i < 3; ++i) {
        const float u0 = static_cast<float>(i);
        builder.add_triangle(apex, base[i + 1], base[i]);
        const std::array<glm::vec2, 3> params{glm::vec2{u0 + 0.5f, 0.0f}, glm::vec2{u0 + 1.0f, 1.0f}, glm::vec2{u0, 1.0f}};
        builder.set_facet_params(params);
    }
    GEO::Mesh mesh{3, true};
    builder.write(mesh);
    const Kit_texcoord_report report = check(mesh);
    EXPECT_EQ(report.discontinuous, 0u) << (report.problems.empty() ? std::string{} : report.problems.front());
    EXPECT_GT(report.pole, 0u);
}

TEST(Kit_texcoords, k5_wrong_interior_coordinate_is_not_a_pole)
{
    // A fan of four triangles around an interior vertex of a flat patch whose corner coordinates differ in u and v.
    Kit_mesh_builder builder;
    const uint32_t centre = builder.add_vertex(glm::vec3{0.0f, 0.0f, 0.0f});
    const std::array<glm::vec3, 4> ring{glm::vec3{1.0f, 0.0f, 0.0f}, glm::vec3{0.0f, 1.0f, 0.0f}, glm::vec3{-1.0f, 0.0f, 0.0f}, glm::vec3{0.0f, -1.0f, 0.0f}};
    std::array<uint32_t, 4> rim{};
    for (std::size_t i = 0; i < 4; ++i) {
        rim[i] = builder.add_vertex(ring[i]);
    }
    for (std::size_t i = 0; i < 4; ++i) {
        builder.add_triangle(centre, rim[i], rim[(i + 1) % 4]);
        const glm::vec2 c = (i == 2) ? glm::vec2{0.7f, -0.3f} : glm::vec2{0.0f, 0.0f};
        const std::array<glm::vec2, 3> params{c, glm::vec2{ring[i].x, -ring[i].y}, glm::vec2{ring[(i + 1) % 4].x, -ring[(i + 1) % 4].y}};
        builder.set_facet_params(params);
    }
    GEO::Mesh mesh{3, true};
    builder.write(mesh);
    const Kit_texcoord_report report = check(mesh);
    EXPECT_GT(report.discontinuous, 0u);
    EXPECT_EQ(report.pole, 0u);
}

TEST(Kit_texcoords, k5_seam_vertex_of_a_split_strip_is_not_a_pole)
{
    // A flat strip of two cells in triangles, the second cell's u a whole 4 tiles on: a seam at the middle vertices,
    // whose corners share v and differ in u as a fan apex's do. wrong moves the middle bottom corner of one triangle.
    const auto make_strip = [](const float wrong) -> std::unique_ptr<GEO::Mesh> {
        Kit_mesh_builder builder;
        const uint32_t p0 = builder.add_vertex(glm::vec3{0.0f, 0.0f, 0.0f});
        const uint32_t m0 = builder.add_vertex(glm::vec3{1.0f, 0.0f, 0.0f});
        const uint32_t q0 = builder.add_vertex(glm::vec3{2.0f, 0.0f, 0.0f});
        const uint32_t p1 = builder.add_vertex(glm::vec3{0.0f, 1.0f, 0.0f});
        const uint32_t m1 = builder.add_vertex(glm::vec3{1.0f, 1.0f, 0.0f});
        const uint32_t q1 = builder.add_vertex(glm::vec3{2.0f, 1.0f, 0.0f});
        const auto add = [&builder](const std::array<uint32_t, 3>& corners, const std::array<glm::vec2, 3>& params) {
            builder.add_triangle(corners[0], corners[1], corners[2]);
            builder.set_facet_params(params);
        };
        add({p0, m0, m1}, {glm::vec2{0.0f, 0.0f}, glm::vec2{1.0f, 0.0f}, glm::vec2{1.0f, -1.0f}});
        add({p0, m1, p1}, {glm::vec2{0.0f, 0.0f}, glm::vec2{1.0f, -1.0f}, glm::vec2{0.0f, -1.0f}});
        add({m0, q0, q1}, {glm::vec2{5.0f, 0.0f}, glm::vec2{6.0f, 0.0f}, glm::vec2{6.0f, -1.0f}});
        add({m0, q1, m1}, {glm::vec2{5.0f + wrong, 0.0f}, glm::vec2{6.0f, -1.0f}, glm::vec2{5.0f, -1.0f}});
        std::unique_ptr<GEO::Mesh> mesh = std::make_unique<GEO::Mesh>(3, true);
        builder.write(*mesh);
        return mesh;
    };
    const Kit_texcoord_report clean = check(*make_strip(0.0f));
    EXPECT_EQ(clean.discontinuous, 0u) << (clean.problems.empty() ? std::string{} : clean.problems.front());
    EXPECT_EQ(clean.whole_seams,   1u);
    EXPECT_EQ(clean.pole,          0u);
    // The broken diagonal ends at the seam vertex, its other end agreeing: no fan, so it fails.
    const Kit_texcoord_report wrong = check(*make_strip(0.3f));
    EXPECT_EQ(wrong.pole, 0u);
    EXPECT_EQ(wrong.discontinuous, 2u);
}

TEST(Kit_texcoords, k5_fan_seam_edge_is_a_pole)
{
    // A closed cone of eight triangles, u 0 to 8 around with its ring seam at base vertex 0, each apex corner at the
    // middle of its base cell (T7). The last triangle's apex corner or its seam corner can be moved.
    const auto make_cone = [](const glm::vec2 apex_shift, const glm::vec2 seam_shift) -> std::unique_ptr<GEO::Mesh> {
        Kit_mesh_builder builder;
        const uint32_t apex = builder.add_vertex(glm::vec3{0.0f, 0.5f, 0.0f});
        std::array<uint32_t, 8> base{};
        for (std::size_t i = 0; i < 8; ++i) {
            const float angle = static_cast<float>(i) * glm::two_pi<float>() / 8.0f;
            base[i] = builder.add_vertex(glm::vec3{std::cos(angle), 0.0f, -std::sin(angle)});
        }
        for (std::size_t i = 0; i < 8; ++i) {
            const float u0   = static_cast<float>(i);
            const bool  last = (i == 7);
            builder.add_triangle(apex, base[(i + 1) % 8], base[i]);
            const std::array<glm::vec2, 3> params{
                glm::vec2{u0 + 0.5f, 0.0f} + (last ? apex_shift : glm::vec2{0.0f}),
                glm::vec2{u0 + 1.0f, 1.0f} + (last ? seam_shift : glm::vec2{0.0f}),
                glm::vec2{u0, 1.0f}
            };
            builder.set_facet_params(params);
        }
        std::unique_ptr<GEO::Mesh> mesh = std::make_unique<GEO::Mesh>(3, true);
        builder.write(*mesh);
        return mesh;
    };
    const Kit_texcoord_report clean = check(*make_cone(glm::vec2{0.0f}, glm::vec2{0.0f}));
    EXPECT_EQ(clean.discontinuous, 0u) << (clean.problems.empty() ? std::string{} : clean.problems.front());
    EXPECT_EQ(clean.pole,          8u);
    // The apex corner off the middle of its cell: across the seam edge the apex corners differ by other than one cell.
    const Kit_texcoord_report off_middle = check(*make_cone(glm::vec2{-0.2f, 0.0f}, glm::vec2{0.0f}));
    EXPECT_EQ(off_middle.discontinuous, 1u);
    EXPECT_EQ(off_middle.pole,          7u);
    // The apex corner moved along: no fan.
    const Kit_texcoord_report along = check(*make_cone(glm::vec2{0.0f, 0.2f}, glm::vec2{0.0f}));
    EXPECT_EQ(along.pole, 0u);
    EXPECT_GT(along.discontinuous, 0u);
    // The seam corner moved along too: the ring ends differ in both coordinates.
    const Kit_texcoord_report both = check(*make_cone(glm::vec2{0.0f}, glm::vec2{0.0f, 1.0f}));
    EXPECT_EQ(both.discontinuous, 1u);
    EXPECT_EQ(both.pole,          7u);
}

TEST(Kit_texcoords, k5_planar_facets_bent_with_a_jump_fail)
{
    // Two quads bent by 10 degrees about their shared edge, each mapped by T4 in its own plane: v jumps at the bend by
    // a constant, which is no ring seam.
    const float s = std::sin(glm::radians(10.0f));
    const float c = std::cos(glm::radians(10.0f));
    const auto make_bent = [s, c](const bool planar) -> std::unique_ptr<GEO::Mesh> {
        Kit_mesh_builder builder;
        const editor::Kit_texture_scope scope{builder, 0.0f, Kit_texture_kind::metric, 1.0f - c}; // the jump stated as a period along v
        const uint32_t a = builder.add_vertex(glm::vec3{0.0f, 0.0f, 0.0f});
        const uint32_t b = builder.add_vertex(glm::vec3{1.0f, 0.0f, 0.0f});
        const uint32_t e = builder.add_vertex(glm::vec3{1.0f, 1.0f, 0.0f});
        const uint32_t d = builder.add_vertex(glm::vec3{0.0f, 1.0f, 0.0f});
        const uint32_t f = builder.add_vertex(glm::vec3{1.0f, 1.0f + c, s});
        const uint32_t g = builder.add_vertex(glm::vec3{0.0f, 1.0f + c, s});
        builder.add_quad(a, b, e, d);
        builder.set_facet_params(unit_params(0.0f));
        builder.add_quad(d, e, f, g);
        // The jump of T4 in metric coordinates, as around an `along` member: a seam along v.
        builder.set_facet_params(std::array<glm::vec2, 4>{glm::vec2{0.0f, -c}, glm::vec2{1.0f, -c}, glm::vec2{1.0f, -2.0f * c}, glm::vec2{0.0f, -2.0f * c}});
        if (planar) {
            builder.map_planar(0, editor::Kit_texture_frame{});
        }
        std::unique_ptr<GEO::Mesh> mesh = std::make_unique<GEO::Mesh>(3, true);
        builder.write(*mesh);
        return mesh;
    };
    const Kit_texcoord_report planar = check(*make_bent(true));
    EXPECT_EQ(planar.discontinuous,    1u);
    EXPECT_EQ(planar.fractional_seams, 0u);
    const Kit_texcoord_report metric = check(*make_bent(false));
    EXPECT_EQ(metric.discontinuous,    0u);
    EXPECT_EQ(metric.fractional_seams, 1u);
}

TEST(Kit_texcoords, k4_planar_shear_fails)
{
    // A rhombus of unit sides at 80 degrees mapped to a unit square: one metre per tile along u and v, but sheared.
    const float s = std::sin(glm::radians(10.0f));
    const float c = std::cos(glm::radians(10.0f));
    const std::array<glm::vec3, 4> rhombus{glm::vec3{0.0f, 0.0f, 0.0f}, glm::vec3{1.0f, 0.0f, 0.0f}, glm::vec3{1.0f + s, c, 0.0f}, glm::vec3{s, c, 0.0f}};
    EXPECT_EQ(check(*make_shaped_quad(rhombus, unit_params(0.0f), Kit_texture_kind::planar)).density, 1u);
    EXPECT_EQ(check(*make_shaped_quad(rhombus, unit_params(0.0f), Kit_texture_kind::metric)).density, 0u);
}

TEST(Kit_texcoords, k5_continuity_and_seams)
{
    // Two unit quads sharing the edge at x = 1; each quad states the periods (s, t) of its Kit_texture_scope.
    const auto make_pair = [](
        const std::array<glm::vec2, 4>& second,
        const uint32_t                  second_slot,
        const glm::vec2                 first_period  = glm::vec2{0.0f},
        const glm::vec2                 second_period = glm::vec2{0.0f}
    ) -> std::unique_ptr<GEO::Mesh> {
        Kit_mesh_builder builder;
        {
            const editor::Kit_texture_scope scope{builder, first_period.x, Kit_texture_kind::metric, first_period.y};
            add_quad_at(builder, 0.0f, unit_params(0.0f));
        }
        builder.set_slot(second_slot);
        {
            const editor::Kit_texture_scope scope{builder, second_period.x, Kit_texture_kind::metric, second_period.y};
            add_quad_at(builder, 1.0f, second, 2, 3); // the first quad's vertices 2 and 3 are at x = 1
        }
        std::unique_ptr<GEO::Mesh> mesh = std::make_unique<GEO::Mesh>(3, true);
        builder.write(*mesh);
        return mesh;
    };
    const auto shifted = [](const float u, const float v) -> std::array<glm::vec2, 4> {
        std::array<glm::vec2, 4> params = unit_params(1.0f);
        for (glm::vec2& t : params) {
            t += glm::vec2{u, v};
        }
        return params;
    };
    // Continuous.
    {
        const Kit_texcoord_report report = check(*make_pair(unit_params(1.0f), 0));
        EXPECT_EQ(report.discontinuous, 0u);
        EXPECT_EQ(report.whole_seams, 0u);
        EXPECT_EQ(report.fractional_seams, 0u);
    }
    // A translation equal at both ends by whole tiles is a seam, along u or along v, stated or not.
    for (const glm::vec2 shift : {glm::vec2{2.0f, 0.0f}, glm::vec2{-1.0f, 0.0f}, glm::vec2{0.0f, 1.0f}}) {
        const Kit_texcoord_report report = check(*make_pair(shifted(shift.x, shift.y), 0));
        EXPECT_EQ(report.discontinuous, 0u) << shift.x << " " << shift.y;
        EXPECT_EQ(report.whole_seams, 1u) << shift.x << " " << shift.y;
    }
    // A fraction of a tile is a seam only as the period both facets state along its axis, below two tiles (Q2).
    {
        const glm::vec2 s_period{0.5f, 0.0f};
        const glm::vec2 t_period{0.0f, 0.5f};
        const Kit_texcoord_report stated = check(*make_pair(shifted(0.5f, 0.0f), 0, s_period, s_period));
        EXPECT_EQ(stated.discontinuous, 0u);
        EXPECT_EQ(stated.fractional_seams, 1u);
        EXPECT_EQ(check(*make_pair(shifted(-0.5f, 0.0f), 0, s_period, s_period)).fractional_seams, 1u);
        const Kit_texcoord_report along_v = check(*make_pair(shifted(0.0f, 0.5f), 0, t_period, t_period));
        EXPECT_EQ(along_v.discontinuous, 0u);
        EXPECT_EQ(along_v.fractional_seams, 1u);
        // Not stated, stated by one facet only, stated along the other axis, or another period: discontinuous.
        EXPECT_EQ(check(*make_pair(shifted(0.5f, 0.0f), 0)).discontinuous, 1u);
        EXPECT_EQ(check(*make_pair(shifted(0.5f, 0.0f), 0, s_period, glm::vec2{0.0f})).discontinuous, 1u);
        EXPECT_EQ(check(*make_pair(shifted(0.5f, 0.0f), 0, t_period, t_period)).discontinuous, 1u);
        EXPECT_EQ(check(*make_pair(shifted(0.0f, 0.5f), 0, s_period, s_period)).discontinuous, 1u);
        EXPECT_EQ(check(*make_pair(shifted(0.5f, 0.0f), 0, glm::vec2{0.7f, 0.0f}, glm::vec2{0.7f, 0.0f})).discontinuous, 1u);
        // A period of two tiles or more is whole by T6: a fractional one fails even where stated.
        const glm::vec2 long_period{2.5f, 0.0f};
        const Kit_texcoord_report long_report = check(*make_pair(shifted(2.5f, 0.0f), 0, long_period, long_period));
        EXPECT_EQ(long_report.discontinuous, 1u);
        EXPECT_EQ(long_report.fractional_seams, 0u);
    }
    // A shift along both axes, or one that differs at the two ends, fails.
    {
        EXPECT_EQ(check(*make_pair(shifted(1.0f, 1.0f), 0)).discontinuous, 1u);
        std::array<glm::vec2, 4> skew = unit_params(1.0f);
        skew[0].x += 0.5f;
        EXPECT_EQ(check(*make_pair(skew, 0)).discontinuous, 1u);
    }
    // A pair of two slots is not judged.
    EXPECT_EQ(check(*make_pair(shifted(0.5f, 0.0f), 1)).whole_seams, 0u);
    EXPECT_EQ(check(*make_pair(shifted(0.5f, 0.0f), 1)).discontinuous, 0u);
}

TEST(Kit_texcoords, k5_judges_faceted_shapes_alike)
{
    // U20: a faceted shape's coordinates are judged across the edges within the crease angle, as a smooth one's.
    const auto make_values = [](const Kit_shape_definition& shape, const char* shading) -> editor::Kit_parameter_values {
        editor::Kit_parameter_values values = defaults(shape);
        EXPECT_TRUE(values.set_enum(editor::c_kit_shading_parameter, shading));
        return values;
    };
    const Kit_shape_definition& cylinder = get_shape("basic.cylinder");
    const Kit_texcoord_report faceted = editor::check_kit_shape_texcoords(make_values(cylinder, "faceted"));
    const Kit_texcoord_report smooth  = editor::check_kit_shape_texcoords(make_values(cylinder, "smooth"));
    EXPECT_GT(faceted.whole_seams, 0u);
    EXPECT_EQ(faceted.whole_seams, smooth.whole_seams);
}

TEST(Kit_texcoords, k5_hard_edge_is_not_checked)
{
    // Two facets at a right angle: sharper than the crease angle, so the edge is not smooth.
    Kit_mesh_builder builder;
    const uint32_t a = builder.add_vertex(glm::vec3{0.0f, 0.0f, 0.0f});
    const uint32_t b = builder.add_vertex(glm::vec3{1.0f, 0.0f, 0.0f});
    const uint32_t c = builder.add_vertex(glm::vec3{1.0f, 1.0f, 0.0f});
    const uint32_t d = builder.add_vertex(glm::vec3{0.0f, 1.0f, 0.0f});
    const uint32_t e = builder.add_vertex(glm::vec3{1.0f, 1.0f, 1.0f});
    const uint32_t f = builder.add_vertex(glm::vec3{0.0f, 1.0f, 1.0f});
    builder.add_quad(a, b, c, d);
    builder.set_facet_params(unit_params(0.0f));
    builder.add_quad(d, c, e, f);
    builder.set_facet_params(unit_params(5.0f));
    GEO::Mesh mesh{3, true};
    builder.write(mesh);
    EXPECT_EQ(check(mesh).discontinuous, 0u);
    EXPECT_EQ(check(mesh).whole_seams, 0u);
}

TEST(Kit_texcoords, k5_smooth_from_edge_is_checked)
{
    // The same right angle under set_smooth_from(): the generator's corner normals agree, so the edge shades smooth.
    Kit_mesh_builder builder;
    const uint32_t a = builder.add_vertex(glm::vec3{0.0f, 0.0f, 0.0f});
    const uint32_t b = builder.add_vertex(glm::vec3{1.0f, 0.0f, 0.0f});
    const uint32_t c = builder.add_vertex(glm::vec3{1.0f, 1.0f, 0.0f});
    const uint32_t d = builder.add_vertex(glm::vec3{0.0f, 1.0f, 0.0f});
    const uint32_t e = builder.add_vertex(glm::vec3{1.0f, 1.0f, 1.0f});
    const uint32_t f = builder.add_vertex(glm::vec3{0.0f, 1.0f, 1.0f});
    builder.add_quad(a, b, c, d);
    builder.set_facet_params(unit_params(0.0f));
    builder.add_quad(d, c, e, f);
    builder.set_facet_params(std::array<glm::vec2, 4>{glm::vec2{0.0f, -1.0f}, glm::vec2{1.5f, -1.0f}, glm::vec2{1.5f, -2.0f}, glm::vec2{0.0f, -2.0f}}); // c differs: no translation
    builder.set_smooth_from(a);
    GEO::Mesh mesh{3, true};
    builder.write(mesh);
    EXPECT_EQ(check(mesh).discontinuous, 1u);
}

TEST(Kit_texcoords, k7_bounds_by_slot)
{
    std::unique_ptr<GEO::Mesh> a = make_quad(unit_params(0.0f), Kit_texture_kind::metric);
    std::unique_ptr<GEO::Mesh> b = make_quad(unit_params(0.0f), Kit_texture_kind::metric);
    EXPECT_EQ(editor::count_kit_texcoord_bound_differences(*a, *b), 0u);
    std::unique_ptr<GEO::Mesh> c = make_quad(unit_params(0.0f, 1.5f), Kit_texture_kind::metric);
    EXPECT_EQ(editor::count_kit_texcoord_bound_differences(*a, *c), 1u);
    // A slot in one mesh only.
    Kit_mesh_builder builder;
    add_quad_at(builder, 0.0f, unit_params(0.0f));
    builder.set_slot(1);
    add_quad_at(builder, 2.0f, unit_params(2.0f));
    GEO::Mesh two_slots{3, true};
    builder.write(two_slots);
    EXPECT_EQ(editor::count_kit_texcoord_bound_differences(*a, two_slots), 1u);
    // Within 2 % of the span is equal; planar facets are left out.
    std::unique_ptr<GEO::Mesh> close = make_quad(unit_params(0.0f, 1.01f), Kit_texture_kind::metric);
    EXPECT_EQ(editor::count_kit_texcoord_bound_differences(*a, *close), 0u);
    // Just inside and just outside 2 % of the larger span (1.019 and 1.022 against 1), and the floor on a small span.
    EXPECT_EQ(editor::count_kit_texcoord_bound_differences(*a, *make_quad(unit_params(0.0f, 1.019f), Kit_texture_kind::metric)), 0u);
    EXPECT_EQ(editor::count_kit_texcoord_bound_differences(*a, *make_quad(unit_params(0.0f, 1.022f), Kit_texture_kind::metric)), 1u);
    std::unique_ptr<GEO::Mesh> small_span = make_quad(unit_params(0.0f, 0.01f), Kit_texture_kind::metric);
    EXPECT_EQ(editor::count_kit_texcoord_bound_differences(*small_span, *make_quad(unit_params(0.0f, 0.0105f), Kit_texture_kind::metric)), 0u);
    EXPECT_EQ(editor::count_kit_texcoord_bound_differences(*small_span, *make_quad(unit_params(0.0f, 0.0115f), Kit_texture_kind::metric)), 1u);
    std::unique_ptr<GEO::Mesh> planar_a = make_quad(unit_params(0.0f),       Kit_texture_kind::planar);
    std::unique_ptr<GEO::Mesh> planar_b = make_quad(unit_params(0.0f, 1.5f), Kit_texture_kind::planar);
    EXPECT_EQ(editor::count_kit_texcoord_bound_differences(*planar_a, *planar_b), 0u);
    EXPECT_EQ(editor::count_kit_texcoord_bound_differences(*a, *planar_a), 1u);
}

namespace {

// The builder's mesh processed as process_kit_geometry() does for a smooth piece: corner normals, then tangents.
auto process_smooth(const Kit_mesh_builder& builder, const float crease_degrees = 80.0f) -> std::shared_ptr<erhe::geometry::Geometry>
{
    std::shared_ptr<erhe::geometry::Geometry> geometry = std::make_shared<erhe::geometry::Geometry>("k6");
    builder.write(geometry->get_mesh());
    geometry->process({.flags = erhe::geometry::Geometry::process_flag_connect | erhe::geometry::Geometry::process_flag_build_edges});
    editor::set_crease_corner_normals(*geometry.get(), crease_degrees);
    editor::set_kit_tangents(*geometry.get(), editor::Kit_tangents::final);
    return geometry;
}

auto check_tangents(const erhe::geometry::Geometry& geometry, const Kit_normal_style style = Kit_normal_style::smooth) -> Kit_texcoord_report
{
    Kit_texcoord_report report;
    editor::check_kit_tangents(geometry.get_mesh(), style, report);
    return report;
}

} // anonymous namespace

TEST(Kit_texcoords, k6_tangents_from_texcoord_0)
{
    Kit_mesh_builder builder;
    add_quad_at(builder, 0.0f, unit_params(0.0f));
    const std::shared_ptr<erhe::geometry::Geometry> geometry = process_smooth(builder);
    const Kit_texcoord_report report = check_tangents(*geometry.get());
    EXPECT_EQ(report.tangents, 0u) << (report.problems.empty() ? std::string{} : report.problems.front());
    EXPECT_TRUE(report.is_valid());
    // Faceted: the facet normal is the one checked.
    EXPECT_EQ(check_tangents(*geometry.get(), Kit_normal_style::faceted).tangents, 0u);
}

TEST(Kit_texcoords, k6_smooth_bend_is_square_to_the_corner_normals)
{
    // Two quads folded 30 degrees along their shared edge: the shared corners take the averaged normal, the tangents
    // run along u (across the fold) at right angles to it.
    Kit_mesh_builder builder;
    const float    s  = std::sin(glm::radians(30.0f));
    const float    co = std::cos(glm::radians(30.0f));
    const uint32_t a  = builder.add_vertex(glm::vec3{0.0f, 0.0f, 0.0f});
    const uint32_t b  = builder.add_vertex(glm::vec3{1.0f, 0.0f, 0.0f});
    const uint32_t c  = builder.add_vertex(glm::vec3{1.0f, 1.0f, 0.0f});
    const uint32_t d  = builder.add_vertex(glm::vec3{0.0f, 1.0f, 0.0f});
    const uint32_t e  = builder.add_vertex(glm::vec3{1.0f + co, 0.0f, -s});
    const uint32_t f  = builder.add_vertex(glm::vec3{1.0f + co, 1.0f, -s});
    builder.add_quad(a, b, c, d);
    builder.set_facet_params(std::array<glm::vec2, 4>{glm::vec2{0.0f, 0.0f}, glm::vec2{1.0f, 0.0f}, glm::vec2{1.0f, -1.0f}, glm::vec2{0.0f, -1.0f}});
    builder.add_quad(b, e, f, c);
    builder.set_facet_params(std::array<glm::vec2, 4>{glm::vec2{1.0f, 0.0f}, glm::vec2{2.0f, 0.0f}, glm::vec2{2.0f, -1.0f}, glm::vec2{1.0f, -1.0f}});
    const std::shared_ptr<erhe::geometry::Geometry> geometry = process_smooth(builder);
    const Kit_texcoord_report report = check_tangents(*geometry.get());
    EXPECT_EQ(report.tangents, 0u) << (report.problems.empty() ? std::string{} : report.problems.front());
}

// Kit_mesh_builder::write(): the normal of a smooth group does not depend on the corner it is made for. The groups are
// not in the mesh, so an edge counts as within one where its facets are bent and their normals at its end still agree.
TEST(Kit_texcoords, corners_of_a_smooth_group_have_equal_normal_bits)
{
    constexpr float normal_tolerance = 1.0e-5f;
    constexpr float bent_limit       = 0.9999f; // coplanar facets on both sides of a hard edge agree as well
    std::size_t     total_count      = 0;
    for (const Kit_shape_definition& shape : get_library().get_shapes()) {
        const std::unique_ptr<GEO::Mesh> mesh = generate(defaults(shape));
        const erhe::geometry::Attribute_present<GEO::vec3f> normals{mesh->facet_corners.attributes(), erhe::geometry::Attribute_descriptors::s_normal};
        std::map<std::pair<GEO::index_t, GEO::index_t>, std::pair<GEO::index_t, GEO::index_t>> corner_of_edge; // directed edge -> facet, local corner of its first vertex
        for (const GEO::index_t facet : mesh->facets) {
            const GEO::index_t count = mesh->facets.nb_vertices(facet);
            for (GEO::index_t i = 0; i < count; ++i) {
                corner_of_edge[{mesh->facets.vertex(facet, i), mesh->facets.vertex(facet, (i + 1) % count)}] = {facet, i};
            }
        }
        std::size_t differing_count = 0;
        for (const auto& [edge, corner] : corner_of_edge) {
            const auto other = corner_of_edge.find({edge.second, edge.first});
            if (other == corner_of_edge.end()) {
                continue;
            }
            const auto [facet_b, first_b] = other->second;
            const GEO::vec3f facet_normal_a = GEO::normalize(erhe::geometry::mesh_facet_normalf(*mesh, corner.first));
            const GEO::vec3f facet_normal_b = GEO::normalize(erhe::geometry::mesh_facet_normalf(*mesh, facet_b));
            if (GEO::dot(facet_normal_a, facet_normal_b) > bent_limit) {
                continue;
            }
            // The other direction of the edge tests its other end.
            const std::optional<GEO::vec3f> a = normals.try_get(mesh->facets.corner(corner.first, corner.second));
            const std::optional<GEO::vec3f> b = normals.try_get(mesh->facets.corner(facet_b, (first_b + 1) % mesh->facets.nb_vertices(facet_b)));
            if (!a.has_value() || !b.has_value() || (GEO::length(a.value() - b.value()) > normal_tolerance)) {
                continue;
            }
            ++total_count;
            differing_count += ((a->x != b->x) || (a->y != b->y) || (a->z != b->z)) ? 1 : 0;
        }
        EXPECT_EQ(differing_count, 0u) << shape.id;
    }
    EXPECT_GT(total_count, 1000u);
}

TEST(Kit_texcoords, k6_no_tangent_seam_across_a_smooth_edge)
{
    // At both ends of an edge its two facets have the same normal and coordinates but for rounding: one tangent.
    const auto near_equal = [](const float a, const float b) -> bool { return std::abs(a - b) <= 1.0e-5f; };
    for (const char* const id : {"machine.bolt", "harbour.boat", "architecture.stone_lantern", "nature.bush", "nature.tree"}) {
        for (const editor::Kit_tangents tangents : {editor::Kit_tangents::final, editor::Kit_tangents::preview}) {
            std::vector<std::shared_ptr<erhe::geometry::Geometry>> parts;
            ASSERT_EQ(editor::make_kit_part_geometries(defaults(get_shape(id)), parts, tangents), "");
            std::size_t smooth_edge_count = 0;
            std::size_t seam_count        = 0;
            for (const std::shared_ptr<erhe::geometry::Geometry>& part : parts) {
                const GEO::Mesh&                       mesh       = part->get_mesh();
                const erhe::geometry::Mesh_attributes& attributes = part->get_attributes();
                const auto is_smooth = [&attributes, &near_equal](const GEO::index_t a, const GEO::index_t b) -> bool {
                    const GEO::vec3f normal_a   = attributes.corner_normal.get(a);
                    const GEO::vec3f normal_b   = attributes.corner_normal.get(b);
                    const GEO::vec2f texcoord_a = attributes.corner_texcoord_0.get(a);
                    const GEO::vec2f texcoord_b = attributes.corner_texcoord_0.get(b);
                    return
                        near_equal(normal_a.x, normal_b.x) && near_equal(normal_a.y, normal_b.y) && near_equal(normal_a.z, normal_b.z) &&
                        near_equal(texcoord_a.x, texcoord_b.x) && near_equal(texcoord_a.y, texcoord_b.y);
                };
                std::map<std::pair<GEO::index_t, GEO::index_t>, std::pair<GEO::index_t, GEO::index_t>> corners_of_edge; // directed
                for (const GEO::index_t facet : mesh.facets) {
                    for (GEO::index_t i = 0, count = mesh.facets.nb_vertices(facet); i < count; ++i) {
                        const GEO::index_t next = (i + 1) % count;
                        corners_of_edge[{mesh.facets.vertex(facet, i), mesh.facets.vertex(facet, next)}] = {mesh.facets.corner(facet, i), mesh.facets.corner(facet, next)};
                    }
                }
                for (const auto& [edge, corners] : corners_of_edge) {
                    const auto other = corners_of_edge.find({edge.second, edge.first});
                    if ((edge.first > edge.second) || (other == corners_of_edge.end())) {
                        continue;
                    }
                    const std::array<std::pair<GEO::index_t, GEO::index_t>, 2> ends{{{corners.first, other->second.second}, {corners.second, other->second.first}}};
                    if (!is_smooth(ends[0].first, ends[0].second) || !is_smooth(ends[1].first, ends[1].second)) {
                        continue;
                    }
                    ++smooth_edge_count;
                    for (const std::pair<GEO::index_t, GEO::index_t>& end : ends) {
                        const GEO::vec4f difference = attributes.corner_tangent.get(end.first) - attributes.corner_tangent.get(end.second);
                        seam_count += (GEO::length(difference) > 1.0e-2f) ? 1 : 0;
                    }
                }
            }
            EXPECT_GT(smooth_edge_count, 100u) << id;
            EXPECT_EQ(seam_count, 0u) << id << " preview " << (tangents == editor::Kit_tangents::preview) << " of " << smooth_edge_count << " smooth edges";
        }
    }
}

TEST(Kit_texcoords, k6_missing_and_mirrored_fail)
{
    // No texture coordinate 0: no tangent, the facet's corners fail.
    {
        Kit_mesh_builder builder;
        const uint32_t a = builder.add_vertex(glm::vec3{0.0f, 0.0f, 0.0f});
        const uint32_t b = builder.add_vertex(glm::vec3{1.0f, 0.0f, 0.0f});
        const uint32_t c = builder.add_vertex(glm::vec3{0.0f, 1.0f, 0.0f});
        builder.add_triangle(a, b, c);
        const std::shared_ptr<erhe::geometry::Geometry> geometry = process_smooth(builder);
        EXPECT_FALSE(geometry->get_attributes().corner_tangent.has(geometry->get_mesh().facets.corner(0, 0)));
        EXPECT_EQ(check_tangents(*geometry.get()).tangents, 3u);
    }
    // A mirrored map: w = -1 at every corner.
    {
        Kit_mesh_builder builder;
        const std::array<glm::vec2, 4> flipped{glm::vec2{1.0f, 0.0f}, glm::vec2{0.0f, 0.0f}, glm::vec2{0.0f, -1.0f}, glm::vec2{1.0f, -1.0f}};
        add_quad_at(builder, 0.0f, flipped);
        const std::shared_ptr<erhe::geometry::Geometry> geometry = process_smooth(builder);
        EXPECT_EQ(check_tangents(*geometry.get()).tangents, 4u);
    }
    // A tangent tilted off the normal plane, and one across u.
    {
        Kit_mesh_builder builder;
        add_quad_at(builder, 0.0f, unit_params(0.0f));
        const std::shared_ptr<erhe::geometry::Geometry> geometry = process_smooth(builder);
        const GEO::Mesh& mesh = geometry->get_mesh();
        const float r = std::sqrt(0.5f);
        geometry->get_attributes().corner_tangent.set(mesh.facets.corner(0, 0), GEO::vec4f{r, 0.0f, r, 1.0f});
        geometry->get_attributes().corner_tangent.set(mesh.facets.corner(0, 1), GEO::vec4f{0.0f, 1.0f, 0.0f, 1.0f});
        EXPECT_EQ(check_tangents(*geometry.get()).tangents, 2u);
    }
}

TEST(Kit_texcoords, k6_untextured_facet_leaves_its_neighbour_alone)
{
    // A textured quad beside one without coordinates, sharing an edge: the untextured quad gets no tangent (the
    // renderer's fallback basis) and the textured quad's tangents are those it has alone.
    Kit_mesh_builder alone;
    add_quad_at(alone, 0.0f, unit_params(0.0f));
    const std::shared_ptr<erhe::geometry::Geometry> reference = process_smooth(alone);

    Kit_mesh_builder builder;
    add_quad_at(builder, 0.0f, unit_params(0.0f));
    const uint32_t e = builder.add_vertex(glm::vec3{2.0f, 0.0f, 0.0f});
    const uint32_t f = builder.add_vertex(glm::vec3{2.0f, 1.0f, 0.0f});
    builder.add_quad(2, e, f, 3); // the first quad's vertices 2 and 3 are at x = 1
    const std::shared_ptr<erhe::geometry::Geometry> geometry = process_smooth(builder);
    EXPECT_EQ(check_tangents(*geometry.get()).tangents, 4u);
    const GEO::Mesh& mesh = geometry->get_mesh();
    for (GEO::index_t c = 0; c < 4; ++c) {
        EXPECT_FALSE(geometry->get_attributes().corner_tangent.has(mesh.facets.corner(1, c)));
        const GEO::vec4f with  = geometry ->get_attributes().corner_tangent.get(mesh.facets.corner(0, c));
        const GEO::vec4f lone  = reference->get_attributes().corner_tangent.get(reference->get_mesh().facets.corner(0, c));
        EXPECT_NEAR(with.x, lone.x, 1.0e-6f);
        EXPECT_NEAR(with.y, lone.y, 1.0e-6f);
        EXPECT_NEAR(with.z, lone.z, 1.0e-6f);
        EXPECT_EQ  (with.w, lone.w);
    }
}

namespace {

class Texcoord_values
{
public:
    std::string                  label;
    editor::Kit_parameter_values values;
};

// The seeds of the shape's pin rows ("<id> <seed>" of Kit_shape_rows::pins).
auto get_pin_seeds(const std::string& id) -> std::vector<int>
{
    static const std::vector<Mesh_pin> pins = get_union(&Kit_shape_rows::pins);
    std::vector<int> seeds;
    for (const Mesh_pin& pin : pins) {
        const std::size_t space = pin.name.rfind(' ');
        if ((space != std::string::npos) && (pin.name.compare(0, space, id) == 0) && (space == id.size())) {
            seeds.push_back(std::stoi(pin.name.substr(space + 1)));
        }
    }
    return seeds;
}

// The value sets a shape is checked at: each seed of its pin rows, derived values resolved, in both shadings.
auto get_texcoord_value_sets(const Kit_shape_definition& shape) -> std::vector<Texcoord_values>
{
    std::vector<int> seeds = get_pin_seeds(shape.id);
    EXPECT_FALSE(seeds.empty()) << shape.id << " has no pin row";
    if (seeds.empty()) {
        seeds.push_back(1);
    }
    std::vector<Texcoord_values> sets;
    for (const int seed : seeds) {
        for (const editor::Kit_shading shading : {editor::Kit_shading::faceted, editor::Kit_shading::smooth}) {
            editor::Kit_parameter_values values = defaults(shape);
            EXPECT_TRUE(values.set_int("seed", seed)) << shape.id;
            values.resolve_derived(default_module, default_wall_height);
            EXPECT_TRUE(values.set_enum(editor::c_kit_shading_parameter, editor::c_str(shading))) << shape.id;
            sets.push_back(Texcoord_values{.label = fmt::format("{} seed {} {}", shape.id, seed, editor::c_str(shading)), .values = values});
        }
    }
    return sets;
}

auto describe_texcoords(const Kit_texcoord_report& report) -> std::string
{
    return fmt::format(
        "setup {} K1 {} K2 {} K3 {} K4 {} K5 {} K6 {} K7 {}, first: {}",
        report.setup, report.missing, report.zero_area, report.mirrored, report.density, report.discontinuous, report.tangents, report.detail_bounds,
        (report.problems.empty() ? std::string{"none"} : report.problems.front())
    );
}

enum class Texcoord_check : unsigned int { setup = 0, k1, k2, k3, k4, k5, k6, k7 };

constexpr std::array<Texcoord_check, 8> c_texcoord_checks{
    Texcoord_check::setup, Texcoord_check::k1, Texcoord_check::k2, Texcoord_check::k3,
    Texcoord_check::k4,    Texcoord_check::k5, Texcoord_check::k6, Texcoord_check::k7
};

auto get_check_name(const Texcoord_check check) -> const char*
{
    constexpr std::array<const char*, 8> names{"setup", "K1", "K2", "K3", "K4", "K5", "K6", "K7"};
    return names[static_cast<std::size_t>(check)];
}

auto get_failure_count(const Kit_texcoord_report& report, const Texcoord_check check) -> unsigned int
{
    switch (check) {
        case Texcoord_check::setup: return report.setup;
        case Texcoord_check::k1:    return report.missing;
        case Texcoord_check::k2:    return report.zero_area;
        case Texcoord_check::k3:    return report.mirrored;
        case Texcoord_check::k4:    return report.density;
        case Texcoord_check::k5:    return report.discontinuous;
        case Texcoord_check::k6:    return report.tangents;
        case Texcoord_check::k7:    return report.detail_bounds;
    }
    return 0;
}

// A check a shape is known to fail, and the most failures it may show at one value set.
class Known_failure
{
public:
    Texcoord_check check;
    unsigned int   most;
};

// Every check but the known ones passes at each value set; each known one fails at one value set at least and at
// most its bound at every value set, so a limit that grows or starts passing is seen.
void expect_known_failures(const std::vector<Texcoord_values>& sets, const std::span<const Known_failure> known)
{
    std::array<unsigned int, 8> highest{};
    for (const Texcoord_values& set : sets) {
        const Kit_texcoord_report report = editor::check_kit_shape_texcoords(set.values);
        for (const Texcoord_check check : c_texcoord_checks) {
            const unsigned int count = get_failure_count(report, check);
            highest[static_cast<std::size_t>(check)] = std::max(highest[static_cast<std::size_t>(check)], count);
            const std::span<const Known_failure>::iterator found = std::find_if(
                known.begin(), known.end(), [check](const Known_failure& failure) { return failure.check == check; }
            );
            const unsigned int most = (found != known.end()) ? found->most : 0u;
            EXPECT_LE(count, most) << set.label << ": " << get_check_name(check) << ", " << describe_texcoords(report);
        }
    }
    for (const Known_failure& failure : known) {
        EXPECT_GT(highest[static_cast<std::size_t>(failure.check)], 0u)
            << (sets.empty() ? std::string{} : sets.front().label) << ": " << get_check_name(failure.check) << " passes now";
    }
}

void expect_excluded(const char* id, const std::initializer_list<Known_failure> known)
{
    const std::vector<Texcoord_exclusion>& excluded = get_texcoord_excluded_shapes();
    EXPECT_TRUE(std::any_of(excluded.begin(), excluded.end(), [id](const Texcoord_exclusion& exclusion) { return exclusion.id == id; })) << id;
    expect_known_failures(get_texcoord_value_sets(get_shape(id)), std::span<const Known_failure>{known.begin(), known.size()});
}

} // anonymous namespace

// Every shape is enforced or excluded with a reason, exactly once; the enforced shapes pass at every value set.
TEST(Kit_texcoords, every_shape_of_the_rows)
{
    const std::vector<std::string>&        enforced = get_texcoord_enforced_shapes();
    const std::vector<Texcoord_exclusion>& excluded = get_texcoord_excluded_shapes();
    std::set<std::string> listed;
    for (const std::string& id : enforced) {
        EXPECT_NE(get_library().find(id), nullptr) << id << " is enforced and no shape";
        EXPECT_TRUE(listed.insert(id).second) << id << " is listed twice";
    }
    for (const Texcoord_exclusion& exclusion : excluded) {
        EXPECT_NE(get_library().find(exclusion.id), nullptr) << exclusion.id << " is excluded and no shape";
        EXPECT_FALSE(exclusion.reason.empty()) << exclusion.id;
        EXPECT_TRUE(listed.insert(exclusion.id).second) << exclusion.id << " is listed twice";
    }
    for (const Kit_shape_definition& shape : get_library().get_shapes()) {
        EXPECT_EQ(listed.erase(shape.id), 1u) << shape.id << " is neither enforced nor excluded";
    }
    for (const std::string& id : enforced) {
        const Kit_shape_definition* shape = get_library().find(id);
        if (shape == nullptr) {
            continue;
        }
        for (const Texcoord_values& set : get_texcoord_value_sets(*shape)) {
            const Kit_texcoord_report report = editor::check_kit_shape_texcoords(set.values);
            EXPECT_TRUE(report.is_valid()) << set.label << ": " << describe_texcoords(report);
        }
    }
}

// The excluded shapes, each failing its known checks only.
TEST(Kit_texcoords, excluded_rock_spire)
{
    expect_excluded("nature.rock_spire", {{Texcoord_check::k6, 2}});
}

// The limits the plan's units list (doc/plans/level_kit_texcoords.md "Units"), each with the checks it fails.
TEST(Kit_texcoords, limits)
{
    class Limit
    {
    public:
        const char*                shape_id;
        const char*                settings; // "name=value ...", applied over the defaults
        std::vector<Known_failure> known;
    };
    using enum Texcoord_check;
    const std::vector<Limit> limits{
        {"industrial.tank",            "radius=8.0 height=1.0",                                          {{k5, 24}}}, // C4: a shallow dome
        {"ruin.broken_arch",           "span=0.5 rise=8.0",                                              {{k6, 4}}},  // C4: rising 32 half spans
        {"harbour.boat",               "length=2.0 beam=4.0",                                            {{k5, 5}}},  // C4: wider than long
        {"harbour.boat",               "form=skiff length=2.0 beam=2.0",                                 {{k5, 1}}},  // C4: as wide as long
        {"machine.bolt",               "diameter=0.5 turns=40",                                          {{k5, 2}}},  // C5: a thread turn under 0.04 radii
        {"machine.bolt",               "diameter=0.5 length=0.1",                                        {{k5, 2}}},  // C5
        {"architecture.window_wall",   "shading=smooth thickness=0.15",                                  {{k6, 2}}},  // C6: thinner than 0.18 m
        {"architecture.window_wall",   "shading=smooth thickness=0.02",                                  {{k5, 2}, {k6, 2}}}, // C6: under 0.03 m
        {"architecture.stone_lantern", "cap=square height=0.6 width=2.0",                                {{k5, 16}}}, // C7
        {"nature.log",                 "form=driftwood",                                                 {{k7, 1}}},  // C7, R3H
        {"nature.log",                 "form=driftwood shading=faceted",                                 {{k7, 1}}},
        {"nature.log",                 "length=0.5 width=2.0",                                           {{k7, 1}}},  // R3F: a short wide log
        {"nature.log",                 "length=0.5 width=0.8 seed=6",                                    {{k7, 1}}},  // R3F
        {"nature.log",                 "form=stump segments=14",                                         {{k6, 1}}},  // R3F: stumps
        {"nature.log",                 "form=stump segments=12 seed=2 length=0.5 width=0.8",             {{k6, 2}}},
        {"nature.log",                 "form=stump length=4.0 width=0.3",                                {{k6, 2}}},
        {"nature.log",                 "form=stump length=8.0 width=0.2",                                {{k4, 4}, {k6, 29}}},
        {"nature.shell",               "form=starfish ribs=9",                                           {{k4, 18}}}, // R3F: 1.52 - 1.54 m per tile
        {"nature.shell",               "form=starfish seed=15",                                          {{k4, 6}}},
        {"nature.shell",               "form=conch ribs=11 seed=0",                                      {{k4, 2}}},  // R3F
        {"nature.shell",               "form=conch ribs=11 seed=4",                                      {{k4, 2}}},
        {"nature.rock_arch",           "roughness=0.9 segments=24 shading=smooth",                       {{k6, 1}}},  // C8
        {"nature.cliff",               "height=4.0 depth=3.0 roughness=0.8 shading=smooth strata=layered ledges=0 seed=1", {{k6, 3}}}, // C8
        {"nature.cliff",               "height=4.0 depth=3.0 roughness=0.8 shading=smooth strata=blocky ledges=3 seed=10", {{k6, 6}}},
        {"nature.ground_patch",        "segments=8 size=6.0 dome=0.1 irregularity=0.5",                  {{k6, 2}}},  // C8
        {"nature.ground_patch",        "segments=8 size=6.0 dome=0.1 irregularity=0.6",                  {{k6, 10}}},
        {"nature.stepping_stone",      "diameter=4.0 thickness=0.05 sides=5 seed=0",                     {{k5, 2}}},  // C8
        {"nature.leaf_plant",          "form=fern shading=smooth seed=0",                                {{k6, 5}}},  // C9: croziers
        {"nature.leaf_plant",          "form=tree_fern shading=smooth seed=3",                           {{k6, 3}}}
    };
    const auto apply = [](editor::Kit_parameter_values& values, const std::string& name, const std::string& text) -> bool {
        if (values.set_enum(name, text)) {
            return true;
        }
        if (text.find('.') == std::string::npos) {
            return values.set_int(name, std::stoi(text));
        }
        return values.set_float(name, std::stof(text));
    };
    for (const Limit& limit : limits) {
        editor::Kit_parameter_values values = defaults(get_shape(limit.shape_id));
        const std::string            settings{limit.settings};
        std::size_t                  at = 0;
        while (at < settings.size()) {
            const std::size_t end   = std::min(settings.find(' ', at), settings.size());
            const std::string item  = settings.substr(at, end - at);
            const std::size_t equal = item.find('=');
            ASSERT_NE(equal, std::string::npos) << item;
            EXPECT_TRUE(apply(values, item.substr(0, equal), item.substr(equal + 1))) << limit.shape_id << " " << item;
            at = end + 1;
        }
        const std::vector<Texcoord_values> sets{Texcoord_values{.label = fmt::format("{} {}", limit.shape_id, limit.settings), .values = values}};
        expect_known_failures(sets, limit.known);
    }
}

// Checks that cannot run count as failures.
TEST(Kit_texcoords, setup_failures_count)
{
    const Kit_texcoord_report no_shape = editor::check_kit_shape_texcoords(editor::Kit_parameter_values{});
    EXPECT_EQ(no_shape.setup, 1u);
    EXPECT_FALSE(no_shape.is_valid());

    // A unit quad mapped at the tile: it passes every check.
    const editor::Kit_generator quad = [](const editor::Kit_parameter_values&, GEO::Mesh& mesh) {
        Kit_mesh_builder builder;
        add_quad_at(builder, 0.0f, unit_params(0.0f));
        builder.write(mesh);
    };
    Kit_shape_definition shape;
    shape.id             = "test.quad";
    shape.display_name   = "Quad";
    shape.material_slots = {"surface"};
    shape.mesh_kind      = editor::Kit_mesh_kind::surface;
    shape.generator      = quad;
    const Kit_texcoord_report passing = editor::check_kit_shape_texcoords(defaults(shape));
    EXPECT_TRUE(passing.is_valid()) << describe_texcoords(passing);

    // A second slot no facet uses: no part geometries.
    Kit_shape_definition two_slots = shape;
    two_slots.material_slots = {"surface", "unused"};
    const Kit_texcoord_report no_parts = editor::check_kit_shape_texcoords(defaults(two_slots));
    EXPECT_EQ(no_parts.setup, 1u);
    EXPECT_FALSE(no_parts.is_valid());

    // Following the detail without the detail parameter.
    Kit_shape_definition no_detail = shape;
    no_detail.detail_response = editor::Kit_detail_response::scaled;
    const Kit_texcoord_report detail = editor::check_kit_shape_texcoords(defaults(no_detail));
    EXPECT_EQ(detail.setup, 1u);
    EXPECT_FALSE(detail.is_valid());
}

// K7 through check_kit_shape_texcoords(): a quad whose size follows the detail.
TEST(Kit_texcoords, k7_through_the_shape_check)
{
    const auto make_shape = [](const editor::Kit_generator& generator) -> Kit_shape_definition {
        Kit_shape_definition shape;
        shape.id              = "test.detail_quad";
        shape.display_name    = "Detail quad";
        shape.material_slots  = {"surface"};
        shape.mesh_kind       = editor::Kit_mesh_kind::surface;
        shape.detail_response = editor::Kit_detail_response::scaled;
        shape.generator       = generator;
        editor::Kit_parameter detail;
        detail.name          = editor::c_kit_detail_parameter;
        detail.unit          = editor::Kit_unit::ratio;
        detail.float_default = 0.5f;
        detail.float_min     = editor::c_kit_detail_min;
        detail.float_max     = 1.0f;
        shape.parameters.push_back(detail);
        return shape;
    };
    // The quad 1 + detail wide, mapped at the tile: its bounds follow the detail.
    const Kit_shape_definition follows = make_shape([](const editor::Kit_parameter_values& values, GEO::Mesh& mesh) {
        const float width = 1.0f + values.get_float(editor::c_kit_detail_parameter);
        Kit_mesh_builder builder;
        const uint32_t a = builder.add_vertex(glm::vec3{0.0f,  0.0f, 0.0f});
        const uint32_t b = builder.add_vertex(glm::vec3{width, 0.0f, 0.0f});
        const uint32_t c = builder.add_vertex(glm::vec3{width, 1.0f, 0.0f});
        const uint32_t d = builder.add_vertex(glm::vec3{0.0f,  1.0f, 0.0f});
        builder.add_quad(a, b, c, d);
        builder.set_facet_params(std::array<glm::vec2, 4>{glm::vec2{0.0f, 0.0f}, glm::vec2{width, 0.0f}, glm::vec2{width, -1.0f}, glm::vec2{0.0f, -1.0f}});
        builder.write(mesh);
    });
    const Kit_texcoord_report report = editor::check_kit_shape_texcoords(defaults(follows));
    EXPECT_EQ(report.detail_bounds, 1u) << describe_texcoords(report);
    EXPECT_EQ(report.failure_count(), 1u) << describe_texcoords(report);
    const Kit_shape_definition fixed_size = make_shape([](const editor::Kit_parameter_values&, GEO::Mesh& mesh) {
        Kit_mesh_builder builder;
        add_quad_at(builder, 0.0f, unit_params(0.0f));
        builder.write(mesh);
    });
    const Kit_texcoord_report fixed_report = editor::check_kit_shape_texcoords(defaults(fixed_size));
    EXPECT_TRUE(fixed_report.is_valid()) << describe_texcoords(fixed_report);
}

TEST(Kit_texcoords, k1_non_finite_coordinate_fails)
{
    for (const float bad : {std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity()}) {
        std::array<glm::vec2, 4> params = unit_params(0.0f);
        params[2].x = bad;
        const Kit_texcoord_report report = check(*make_quad(params, Kit_texture_kind::metric));
        EXPECT_EQ(report.missing, 1u) << bad;
        EXPECT_FALSE(report.is_valid()) << bad;
    }
}

TEST(Kit_texcoords, k4_denser_component_without_a_facet_at_the_tile_fails)
{
    // U11: two quads joined continuously, both half a metre wide per tile along u: no facet of the component reaches it.
    Kit_mesh_builder builder;
    const uint32_t a = builder.add_vertex(glm::vec3{0.0f, 0.0f, 0.0f});
    const uint32_t b = builder.add_vertex(glm::vec3{0.5f, 0.0f, 0.0f});
    const uint32_t c = builder.add_vertex(glm::vec3{0.5f, 1.0f, 0.0f});
    const uint32_t d = builder.add_vertex(glm::vec3{0.0f, 1.0f, 0.0f});
    const uint32_t e = builder.add_vertex(glm::vec3{1.0f, 0.0f, 0.0f});
    const uint32_t f = builder.add_vertex(glm::vec3{1.0f, 1.0f, 0.0f});
    builder.add_quad(a, b, c, d);
    builder.set_facet_params(unit_params(0.0f));
    builder.add_quad(b, e, f, c);
    builder.set_facet_params(unit_params(1.0f));
    GEO::Mesh mesh{3, true};
    builder.write(mesh);
    const Kit_texcoord_report report = check(mesh);
    EXPECT_EQ(report.discontinuous, 0u);
    EXPECT_EQ(report.density, 2u);
    EXPECT_EQ(report.taper, 0u);
}

TEST(Kit_texcoords, k4_reach_along_u_and_v_may_come_from_two_facets)
{
    // U11 judges each dense direction by the component: one triangle at the tile along u and dense along v, its
    // neighbour at the tile along v and dense along u, are taper together and each fails alone.
    const auto add_first = [](Kit_mesh_builder& builder) -> std::array<uint32_t, 3> {
        const uint32_t a = builder.add_vertex(glm::vec3{0.0f, 0.0f, 0.0f});
        const uint32_t b = builder.add_vertex(glm::vec3{1.0f, 0.0f, 0.0f});
        const uint32_t c = builder.add_vertex(glm::vec3{0.0f, 0.5f, 0.0f});
        builder.add_triangle(a, b, c);
        builder.set_facet_params(std::array<glm::vec2, 3>{glm::vec2{0.0f, 0.0f}, glm::vec2{1.0f, 0.0f}, glm::vec2{0.0f, -1.0f}});
        return {a, b, c};
    };
    // dP/du = (0.4, 0.3), dP/dv = (0.6, -0.8): half a metre per tile along u, one along v.
    const auto add_second = [](Kit_mesh_builder& builder, const uint32_t b, const uint32_t c) {
        const uint32_t q = builder.add_vertex(glm::vec3{0.4f, 0.8f, 0.0f});
        builder.add_triangle(c, b, q);
        builder.set_facet_params(std::array<glm::vec2, 3>{glm::vec2{0.0f, -1.0f}, glm::vec2{1.0f, 0.0f}, glm::vec2{1.0f, -1.0f}});
    };
    {
        Kit_mesh_builder builder;
        const std::array<uint32_t, 3> first = add_first(builder);
        add_second(builder, first[1], first[2]);
        GEO::Mesh mesh{3, true};
        builder.write(mesh);
        const Kit_texcoord_report report = check(mesh);
        EXPECT_EQ(report.discontinuous, 0u);
        EXPECT_EQ(report.density, 0u) << describe_texcoords(report);
        EXPECT_EQ(report.taper, 2u);
    }
    {
        Kit_mesh_builder builder;
        add_first(builder);
        GEO::Mesh mesh{3, true};
        builder.write(mesh);
        EXPECT_EQ(check(mesh).density, 1u);
    }
    {
        Kit_mesh_builder builder;
        const uint32_t b = builder.add_vertex(glm::vec3{1.0f, 0.0f, 0.0f});
        const uint32_t c = builder.add_vertex(glm::vec3{0.0f, 0.5f, 0.0f});
        add_second(builder, b, c);
        GEO::Mesh mesh{3, true};
        builder.write(mesh);
        EXPECT_EQ(check(mesh).density, 1u);
    }
}

namespace {

// Forms of the c*_forms tests that fail a check R4G made stricter (K5 by U20, seams bounded), pinned until R4F fixes
// their shapes (doc/plans/level_kit_texcoords.md, R4G); keyed by the forms tests' labels.
auto get_r4f_forms() -> const std::map<std::string, std::vector<Known_failure>>&
{
    using enum Texcoord_check;
    static const std::map<std::string, std::vector<Known_failure>> forms{
        {"architecture.window_wall head=flat thickness=0.02", {{k5, 2}}}, // R4F: C6 limit: the groove of a wall under 0.03 m
        {"architecture.window_wall head=pointed thickness=0.02", {{k5, 2}}},
        {"nature.rock_spire form=pinnacle roughness=0.9 segments=20 seed=7 shading=smooth", {{k6, 9}}}, // R4F: corners without a stable tangent
        {"nature.rock_spire form=stack roughness=0.9 segments=20 seed=7 shading=smooth", {{k6, 4}}},
    };
    return forms;
}

// The form passes every check, or fails only the checks get_r4f_forms() pins for it.
void expect_form_texcoords(const std::string& label, const editor::Kit_parameter_values& values)
{
    const std::map<std::string, std::vector<Known_failure>>& known = get_r4f_forms();
    const std::map<std::string, std::vector<Known_failure>>::const_iterator found = known.find(label);
    if (found != known.end()) {
        expect_known_failures(std::vector<Texcoord_values>{Texcoord_values{.label = label, .values = values}}, found->second);
        return;
    }
    const Kit_texcoord_report report = editor::check_kit_shape_texcoords(values);
    EXPECT_TRUE(report.is_valid()) << "FORM " << label << " | " << describe_texcoords(report);
}

} // anonymous namespace

// The forms the defaults leave out: every roof form flat and curved, every column order, the plain entablature.
TEST(Kit_texcoords, c1_forms)
{
    class Form
    {
    public:
        const char* shape_id;
        const char* enum_name;
        const char* enum_value;
        float       curve;
    };
    const std::array<Form, 11> forms{{
        {"architecture.roof",        "form",   "gable",      0.0f},
        {"architecture.roof",        "form",   "gable",      0.3f},
        {"architecture.roof",        "form",   "hip",        0.0f},
        {"architecture.roof",        "form",   "hip",        0.3f},
        {"architecture.roof",        "form",   "shed",       0.3f},
        {"architecture.roof",        "form",   "pyramid",    0.0f},
        {"architecture.roof",        "form",   "pyramid",    0.3f},
        {"architecture.column",      "order",  "doric",      0.0f},
        {"architecture.column",      "order",  "ionic",      0.0f},
        {"architecture.column",      "order",  "corinthian", 0.0f},
        {"architecture.entablature", "frieze", "plain",      0.0f}
    }};
    for (const Form& form : forms) {
        editor::Kit_parameter_values values = defaults(get_shape(form.shape_id));
        ASSERT_TRUE(values.set_enum(form.enum_name, form.enum_value));
        if (form.curve > 0.0f) {
            ASSERT_TRUE(values.set_float("curve", form.curve));
        }
        expect_form_texcoords(fmt::format("{} {} curve {}", form.shape_id, form.enum_value, form.curve), values);
        const editor::Kit_mesh_report mesh_report = editor::check_kit_shape(values);
        EXPECT_TRUE(mesh_report.is_valid()) << form.shape_id << " " << form.enum_value << " curve " << form.curve << ": " << (mesh_report.problems.empty() ? std::string{"none"} : mesh_report.problems.front());
    }
}

// A curved hip or pyramid roof unrolls each side: its coordinates continue across every ring line (a level edge where
// two facets bend by less than 30 degrees; a tile course's end meets its slope at more).
TEST(Kit_texcoords, c1_curved_ring_roof_continues_across_its_rings)
{
    for (const char* const form : {"hip", "pyramid"}) {
        editor::Kit_parameter_values values = defaults(get_shape("architecture.roof"));
        ASSERT_TRUE(values.set_enum("form", form));
        ASSERT_TRUE(values.set_float("curve", 0.3f));
        GEO::Mesh mesh{3, true};
        values.get_shape()->generator(values, mesh);
        GEO::AttributesManager& attributes = mesh.facet_corners.attributes();
        ASSERT_TRUE(attributes.is_defined(erhe::geometry::Attribute_descriptors::s_texcoord_0.present_name));
        erhe::geometry::Attribute_present<GEO::vec2f> texcoord{attributes, erhe::geometry::Attribute_descriptors::s_texcoord_0};
        const auto position = [&mesh](const GEO::index_t v) -> glm::vec3 {
            const GEO::vec3f p = erhe::geometry::get_pointf(mesh.vertices, v);
            return glm::vec3{p.x, p.y, p.z};
        };
        const auto normal = [&mesh, &position](const GEO::index_t f) -> glm::vec3 {
            const glm::vec3 a = position(mesh.facets.vertex(f, 0));
            return glm::normalize(glm::cross(position(mesh.facets.vertex(f, 1)) - a, position(mesh.facets.vertex(f, 2)) - a));
        };
        // (min vertex, max vertex) -> (facet, local corner of the edge's first end)
        std::map<std::pair<GEO::index_t, GEO::index_t>, std::vector<std::pair<GEO::index_t, GEO::index_t>>> edges;
        for (GEO::index_t f = 0; f < mesh.facets.nb(); ++f) {
            for (GEO::index_t c = 0, count = mesh.facets.nb_vertices(f); c < count; ++c) {
                const GEO::index_t a = mesh.facets.vertex(f, c);
                const GEO::index_t b = mesh.facets.vertex(f, (c + 1) % count);
                edges[{std::min(a, b), std::max(a, b)}].emplace_back(f, c);
            }
        }
        const auto get_texcoord = [&mesh, &texcoord](const GEO::index_t f, const GEO::index_t v) -> glm::vec2 {
            for (GEO::index_t c = 0, count = mesh.facets.nb_vertices(f); c < count; ++c) {
                if (mesh.facets.vertex(f, c) == v) {
                    const GEO::vec2f t = texcoord.get(mesh.facets.corner(f, c));
                    return glm::vec2{t.x, t.y};
                }
            }
            return glm::vec2{std::numeric_limits<float>::quiet_NaN()};
        };
        std::size_t ring_lines = 0;
        for (const auto& [key, uses] : edges) {
            if ((uses.size() != 2) || (std::abs(position(key.first).y - position(key.second).y) > 1.0e-5f)) {
                continue;
            }
            const GEO::index_t f0 = uses[0].first;
            const GEO::index_t f1 = uses[1].first;
            if (glm::dot(normal(f0), normal(f1)) < std::cos(glm::radians(30.0f))) {
                continue;
            }
            ++ring_lines;
            for (const GEO::index_t v : {key.first, key.second}) {
                const glm::vec2 t0 = get_texcoord(f0, v);
                const glm::vec2 t1 = get_texcoord(f1, v);
                EXPECT_LT(glm::length(t0 - t1), 1.0e-4f) << form << " facets " << f0 << " and " << f1 << ": " << t0.x << " " << t0.y << " vs " << t1.x << " " << t1.y;
            }
        }
        EXPECT_GT(ring_lines, 8u) << form;
        // Each facet maps in its own plane at the tile (K4 planar).
        EXPECT_EQ(editor::check_kit_texcoords(mesh, 45.0f).density, 0u) << form;
    }
}

// The forms the defaults leave out: the door wall at narrow jambs, a low header and thin, every merlon top, the tower
// square and flat, without slits and unbattered, the pillar round.
TEST(Kit_texcoords, c2_forms)
{
    class Form
    {
    public:
        const char* shape_id;
        const char* name;
        const char* enum_value; // nullptr: number is the value
        float       number;
    };
    const std::array<Form, 18> forms{{
        {"architecture.arch",       "segments",  nullptr,       2.0f},
        {"architecture.arch",       "segments",  nullptr,       3.0f},
        {"architecture.arch",       "segments",  nullptr,       7.0f},
        {"architecture.arch",       "segments",  nullptr,       48.0f},
        {"architecture.arch",       "thickness", nullptr,       0.05f},
        {"architecture.arch",       "depth",     nullptr,       0.05f},
        {"architecture.arch",       "thickness", nullptr,       0.5f}, // thick on the default span of 2 modules
        {"architecture.door_wall",  "length",    nullptr,       2.0f},
        {"architecture.door_wall",  "height",    nullptr,       2.6f},
        {"architecture.door_wall",  "thickness", nullptr,       0.05f},
        {"architecture.battlement", "merlon",    "swallowtail", 0.0f},
        {"architecture.battlement", "merlon",    "pointed",     0.0f},
        {"architecture.tower",      "profile",   "square",      0.0f},
        {"architecture.tower",      "top",       "flat",        0.0f},
        {"architecture.tower",      "slit_rows", nullptr,       0.0f},
        {"architecture.tower",      "slit_rows", nullptr,       2.0f},
        {"architecture.tower",      "batter",    nullptr,       0.0f},
        {"architecture.pillar",     "profile",   "round",       0.0f}
    }};
    for (const Form& form : forms) {
        const Kit_shape_definition&  shape  = get_shape(form.shape_id);
        editor::Kit_parameter_values values = defaults(shape);
        if (form.enum_value != nullptr) {
            ASSERT_TRUE(values.set_enum(form.name, form.enum_value)) << form.shape_id << " " << form.name;
        } else if (!values.set_float(form.name, form.number)) {
            ASSERT_TRUE(values.set_int(form.name, static_cast<int>(form.number))) << form.shape_id << " " << form.name;
        }
        const std::string         name   = fmt::format("{} {} {}", form.shape_id, form.name, (form.enum_value != nullptr) ? std::string{form.enum_value} : fmt::format("{}", form.number));
        expect_form_texcoords(name, values);
        const editor::Kit_mesh_report mesh_report = editor::check_kit_shape(values);
        EXPECT_TRUE(mesh_report.is_valid()) << name << ": " << (mesh_report.problems.empty() ? std::string{"none"} : mesh_report.problems.front());
    }
}

// The forms the defaults leave out of the extra shapes 01 - 16: every enum option, the count extremes and the lengths
// that move a count.
TEST(Kit_texcoords, c3_forms)
{
    class Form
    {
    public:
        const char* shape_id;
        const char* first_name;
        const char* first_value;
        const char* second_name;
        const char* second_value;
    };
    const std::array<Form, 65> forms{{
        {"prop.crate",         "lid",    "open",         "slats",      "5"},
        {"prop.crate",         "lid",    "none",         "slats",      "2"},
        {"prop.barrel",        "pose",   "lying",        "hoops",      "2"},
        {"prop.barrel",        "bulge",  "0.0",          "segments",   "24"},
        {"ruin.broken_wall",   "break",  "jagged",       "steps",      "24"},
        {"ruin.broken_wall",   "break",  "slope",        "steps",      "3"},
        {"ruin.broken_wall",   "break",  "stepped",      "steps",      "12"},
        {"ruin.rubble",        "blocks", "8",            "radius",     "0.5"},
        {"ruin.rubble",        "blocks", "24",           "radius",     "2.0"},
        {"traversal.ladder",   "lean",   "0.0",          "height",     "3.0"},
        {"traversal.ladder",   "lean",   "20.0",         "width",      "1.5"},
        {"harbour.pier",       "braces", "none",         "length",     "6.0"},
        {"harbour.pier",       "braces", "cross",        "pile_depth", "0.5"},
        {"harbour.mooring",    "form",   "bollard",      "rope",       "coil"},
        {"harbour.mooring",    "form",   "cleat",        "rope",       "none"},
        {"harbour.mooring",    "form",   "cleat",        "rope",       "coil"},
        {"harbour.mooring",    "form",   "post",         "rope",       "none"},
        {"harbour.mooring",    "form",   "post",         "rope",       "coil"},
        {"harbour.mooring",    "form",   "pile_cluster", "rope",       "none"},
        {"harbour.mooring",    "form",   "pile_cluster", "rope",       "coil"},
        {"light.lamp_post",    "head",   "lantern",      "arms",       "2"},
        {"light.lamp_post",    "head",   "globe",        "arms",       "0"},
        {"light.lamp_post",    "head",   "globe",        "arms",       "4"},
        {"light.lamp_post",    "head",   "hood",         "arms",       "0"},
        {"light.lamp_post",    "head",   "hood",         "arms",       "1"},
        {"harbour.quay_wall",  "fenders", "0",           "batter",     "0.0"},
        {"harbour.quay_wall",  "fenders", "4",           "batter",     "10.0"},
        {"industrial.pipe",    "form",   "straight",     "flanges",    "none"},
        {"industrial.pipe",    "form",   "elbow",        "flanges",    "ends"},
        {"industrial.pipe",    "form",   "elbow",        "flanges",    "none"},
        {"industrial.pipe",    "form",   "tee",          "flanges",    "ends"},
        {"industrial.pipe",    "form",   "tee",          "flanges",    "none"},
        {"industrial.pipe",    "form",   "straight",     "diameter",   "0.5"},
        {"industrial.pipe",    "form",   "elbow",        "length",     "1.0"},
        {"industrial.pipe",    "form",   "elbow",        "diameter",   "0.5"},
        {"prop.pot",           "form",   "jar",          "neck",       "0.9"},
        {"prop.pot",           "form",   "amphora",      "neck",       "0.3"},
        {"prop.pot",           "form",   "amphora",      "neck",       "0.4"},
        {"prop.pot",           "form",   "urn",          "neck",       "0.6"},
        {"prop.pot",           "form",   "bowl",         "width",      "0.3"},
        {"prop.pot",           "form",   "planter",      "width",      "0.8"},
        {"prop.table",         "form",   "table",        "legs",       "trestles"},
        {"prop.table",         "form",   "bench",        "legs",       "posts"},
        {"prop.table",         "form",   "bench",        "legs",       "trestles"},
        {"prop.table",         "form",   "stool",        "legs",       "posts"},
        {"prop.table",         "form",   "stool",        "legs",       "trestles"},
        {"prop.table",         "form",   "shelf",        "legs",       "posts"},
        {"prop.table",         "form",   "shelf",        "legs",       "trestles"},
        {"prop.market_stall",  "awning", "flat",         "overhang",   "0.0"},
        {"prop.market_stall",  "awning", "peaked",       "overhang",   "0.5"},
        {"prop.market_stall",  "awning", "sloped",       "width",      "8.0"},
        {"prop.cart",          "sides",  "open",         "tilt",       "0.0"},
        {"prop.cart",          "sides",  "boards",       "tilt",       "15.0"},
        {"prop.cart",          "sides",  "rails",        "wheel_radius", "0.8"},
        {"prop.cart",          "sides",  "rails",        "segments",   "16"},
        {"prop.well",          "roof",   "none",         "radius",     "0.4"},
        {"prop.well",          "roof",   "gable",        "radius",     "3.0"},
        {"prop.well",          "roof",   "crossbar",     "segments",   "20"},
        {"prop.signpost",      "arms",   "1",            "lean",       "0.0"},
        {"prop.signpost",      "arms",   "4",            "lean",       "6.0"},
        {"prop.signpost",      "height", "6.0",          "arm_length", "1.5"},
        {"prop.crate",         "width",  "4.0",          "height",     "0.3"},
        {"prop.barrel",        "radius", "1.0",          "height",     "0.4"},
        {"prop.barrel",        "radius", "0.15",         "height",     "2.0"},
        {"ruin.broken_wall",   "length", "64.0",         "height",     "0.5"}
    }};
    const auto apply = [](editor::Kit_parameter_values& values, const char* name, const char* text) -> bool {
        if (values.set_enum(name, text)) {
            return true;
        }
        const std::string_view view{text};
        if (view.find('.') == std::string_view::npos) {
            return values.set_int(name, std::stoi(std::string{view}));
        }
        return values.set_float(name, std::stof(std::string{view}));
    };
    for (const Form& form : forms) {
        editor::Kit_parameter_values values = defaults(get_shape(form.shape_id));
        ASSERT_TRUE(apply(values, form.first_name,  form.first_value))  << form.shape_id << " " << form.first_name;
        ASSERT_TRUE(apply(values, form.second_name, form.second_value)) << form.shape_id << " " << form.second_name;
        expect_form_texcoords(fmt::format("{} {} {} {} {}", form.shape_id, form.first_name, form.first_value, form.second_name, form.second_value), values);
        const editor::Kit_mesh_report mesh_report = editor::check_kit_shape(values);
        EXPECT_TRUE(mesh_report.is_valid()) << form.shape_id << " " << form.first_name << " " << form.first_value << " " << form.second_name << " " << form.second_value << ": " << (mesh_report.problems.empty() ? std::string{"none"} : mesh_report.problems.front());
    }
}

// The forms the defaults leave out of the extra shapes 17 - 36: every enum option, the count extremes and the lengths
// that move a count.
TEST(Kit_texcoords, c4_forms)
{
    class Form
    {
    public:
        const char* shape_id;
        const char* first_name;
        const char* first_value;
        const char* second_name;
        const char* second_value;
    };
    const std::vector<Form> forms{
        {"ruin.broken_pillar",        "profile",   "round",       "segments",      "3"},
        {"ruin.broken_pillar",        "profile",   "round",       "segments",      "64"},
        {"ruin.broken_pillar",        "profile",   "square",      "fallen",        "0"},
        {"ruin.broken_pillar",        "profile",   "square",      "fallen",        "3"},
        {"ruin.broken_pillar",        "standing",  "0.7",         "fallen",        "3"},
        {"ruin.broken_pillar",        "standing",  "0.2",         "width",         "8.0"},
        {"ruin.broken_pillar",        "width",     "0.1",         "height",        "0.5"},
        {"ruin.broken_arch",          "segments",  "2",           "gap",           "0.5"},
        {"ruin.broken_arch",          "segments",  "48",          "gap",           "0.15"},
        {"ruin.broken_arch",          "gap",       "0.5",         "gap_center",    "0.25"},
        {"ruin.broken_arch",          "gap",       "0.3",         "gap_center",    "0.75"},
        {"ruin.broken_arch",          "span",      "16.0",        "rise",          "0.4"},
        {"ruin.broken_arch",          "span",      "2.0",         "rise",          "8.0"},
        {"ruin.broken_arch",          "thickness", "2.0",         "depth",         "4.0"},
        {"light.lantern",             "mount",     "hanging",     "chain_length",  "4.0"},
        {"light.lantern",             "mount",     "bracket",     "sides",         "8"},
        {"light.lantern",             "mount",     "standing",    "sides",         "4"},
        {"light.lantern",             "mount",     "hanging",     "sides",         "5"},
        {"light.lantern",             "size",      "1.5",         "sides",         "4"},
        {"light.lantern",             "size",      "0.15",        "sides",         "8"},
        {"light.fire",                "form",      "torch",       "flame",         "1.5"},
        {"light.fire",                "form",      "torch",       "flame",         "0.1"},
        {"light.fire",                "form",      "campfire",    "flame",         "1.5"},
        {"light.fire",                "form",      "campfire",    "flame",         "0.1"},
        {"light.fire",                "form",      "brazier",     "flame",         "1.5"},
        {"light.fire",                "form",      "brazier",     "size",          "2.0"},
        {"light.fire",                "form",      "brazier",     "size",          "0.3"},
        {"light.fire",                "form",      "torch",       "size",          "2.0"},
        {"light.fire",                "form",      "torch",       "size",          "0.3"},
        {"light.fire",                "form",      "campfire",    "size",          "2.0"},
        {"light.fire",                "form",      "campfire",    "size",          "0.3"},
        {"harbour.buoy",              "form",      "cone",        "tilt",          "12.0"},
        {"harbour.buoy",              "form",      "sphere",      "segments",      "16"},
        {"harbour.buoy",              "form",      "spar",        "segments",      "8"},
        {"harbour.buoy",              "form",      "can",         "bands",         "3"},
        {"harbour.buoy",              "form",      "cone",        "bands",         "3"},
        {"harbour.buoy",              "form",      "sphere",      "bands",         "3"},
        {"harbour.buoy",              "form",      "spar",        "bands",         "3"},
        {"harbour.buoy",              "form",      "sphere",      "size",          "3.0"},
        {"harbour.buoy",              "form",      "spar",        "size",          "0.4"},
        {"harbour.buoy",              "form",      "cone",        "size",          "3.0"},
        {"harbour.buoy",              "form",      "can",         "size",          "0.4"},
        {"traversal.trestle",         "braces",    "0",           "splay",         "0.0"},
        {"traversal.trestle",         "braces",    "3",           "splay",         "15.0"},
        {"traversal.trestle",         "height",    "16.0",        "width",         "8.0"},
        {"traversal.trestle",         "height",    "0.5",         "width",         "0.5"},
        {"traversal.scaffold",        "braces",    "none",        "levels",        "1"},
        {"traversal.scaffold",        "braces",    "single",      "levels",        "6"},
        {"traversal.scaffold",        "braces",    "cross",       "width",         "8.0"},
        {"traversal.scaffold",        "braces",    "single",      "depth",         "4.0"},
        {"traversal.scaffold",        "width",     "1.0",         "depth",         "1.0"},
        {"traversal.scaffold",        "level_height", "6.0",         "levels",        "2"},
        {"architecture.tunnel",       "profile",   "square",      "bore_width",    "8.0"},
        {"architecture.tunnel",       "profile",   "pointed",     "bore_width",    "8.0"},
        {"architecture.tunnel",       "profile",   "round",       "bore_height",   "8.0"},
        {"architecture.tunnel",       "profile",   "pointed",     "bore_height",   "2.3"},
        {"architecture.tunnel",       "profile",   "round",       "bore_width",    "1.2"},
        {"architecture.tunnel",       "profile",   "pointed",     "bore_width",    "1.2"},
        {"architecture.tunnel",       "profile",   "round",       "wall",          "2.0"},
        {"architecture.tunnel",       "profile",   "pointed",     "wall",          "0.1"},
        {"architecture.tunnel",       "profile",   "round",       "segments",      "2"},
        {"architecture.tunnel",       "profile",   "pointed",     "segments",      "48"},
        {"architecture.tunnel",       "profile",   "square",      "length",        "32.0"},
        {"architecture.tunnel",       "profile",   "round",       "segments",      "48"},
        {"architecture.tunnel",       "profile",   "square",      "bore_height",   "8.0"},
        {"harbour.cargo",             "load",      "sacks",       "layers",        "3"},
        {"harbour.cargo",             "load",      "barrels",     "layers",        "3"},
        {"harbour.cargo",             "load",      "mixed",       "layers",        "3"},
        {"harbour.cargo",             "load",      "crates",      "fill",          "0.5"},
        {"harbour.cargo",             "load",      "mixed",       "fill",          "1.0"},
        {"harbour.cargo",             "load",      "barrels",     "width",         "3.0"},
        {"harbour.cargo",             "load",      "sacks",       "width",         "0.6"},
        {"harbour.crane",             "form",      "derrick",     "jib_angle",     "10.0"},
        {"harbour.crane",             "form",      "derrick",     "jib_angle",     "60.0"},
        {"harbour.crane",             "form",      "tower",       "jib_angle",     "10.0"},
        {"harbour.crane",             "form",      "tower",       "jib_angle",     "60.0"},
        {"harbour.crane",             "form",      "tower",       "height",        "40.0"},
        {"harbour.crane",             "form",      "derrick",     "height",        "2.0"},
        {"harbour.crane",             "form",      "derrick",     "jib_length",    "20.0"},
        {"harbour.crane",             "form",      "tower",       "jib_length",    "1.0"},
        {"harbour.lighthouse",        "gallery",   "none",        "bands",         "1"},
        {"harbour.lighthouse",        "gallery",   "rail",        "bands",         "6"},
        {"harbour.lighthouse",        "segments",  "8",           "taper",         "0.5"},
        {"harbour.lighthouse",        "segments",  "24",          "taper",         "0.9"},
        {"harbour.lighthouse",        "height",    "60.0",        "base_radius",   "10.0"},
        {"harbour.lighthouse",        "height",    "6.0",         "base_radius",   "1.0"},
        {"harbour.lighthouse",        "taper",     "0.5",         "base_radius",   "10.0"},
        {"industrial.tank",           "pose",      "lying",       "ends",          "flat"},
        {"industrial.tank",           "pose",      "lying",       "ends",          "dome"},
        {"industrial.tank",           "pose",      "lying",       "ends",          "cone"},
        {"industrial.tank",           "pose",      "upright",     "ends",          "flat"},
        {"industrial.tank",           "pose",      "upright",     "ends",          "cone"},
        {"industrial.tank",           "ends",      "dome",        "bands",         "0"},
        {"industrial.tank",           "ends",      "cone",        "bands",         "4"},
        {"industrial.tank",           "ends",      "flat",        "segments",      "8"},
        {"industrial.tank",           "ends",      "dome",        "segments",      "24"},
        {"industrial.tank",           "radius",    "0.3",         "height",        "32.0"},
        {"industrial.tank",           "radius",    "8.0",         "height",        "3.0"},
        {"industrial.tank",           "pose",      "lying",       "radius",        "8.0"},
        {"industrial.truss",          "pattern",   "pratt",       "bays",          "2"},
        {"industrial.truss",          "pattern",   "cross",       "bays",          "16"},
        {"industrial.truss",          "pattern",   "warren",      "bays",          "16"},
        {"industrial.truss",          "pattern",   "pratt",       "length",        "32.0"},
        {"industrial.truss",          "pattern",   "cross",       "width",         "4.0"},
        {"industrial.container",      "length",    "short",       "door",          "ajar"},
        {"industrial.container",      "length",    "long",        "door",          "open"},
        {"industrial.container",      "length",    "standard",    "ribs",          "2"},
        {"industrial.container",      "length",    "long",        "ribs",          "6"},
        {"industrial.container",      "door",      "ajar",        "door_angle",    "60.0"},
        {"industrial.vent",           "form",      "louvre_box",  "slats",         "3"},
        {"industrial.vent",           "form",      "fan",         "slats",         "8"},
        {"industrial.vent",           "form",      "stack",       "slats",         "3"},
        {"industrial.vent",           "form",      "duct_elbow",  "slats",         "8"},
        {"industrial.vent",           "form",      "fan",         "width",         "4.0"},
        {"industrial.vent",           "form",      "stack",       "height",        "4.0"},
        {"industrial.vent",           "form",      "duct_elbow",  "width",         "0.3"},
        {"industrial.antenna",        "form",      "dish",        "elements",      "5"},
        {"industrial.antenna",        "form",      "dish",        "tilt",          "40.0"},
        {"industrial.antenna",        "form",      "whip",        "elements",      "5"},
        {"industrial.antenna",        "form",      "array",       "elements",      "5"},
        {"industrial.antenna",        "form",      "array",       "tilt",          "40.0"},
        {"industrial.antenna",        "form",      "dish",        "height",        "20.0"},
        {"industrial.antenna",        "form",      "whip",        "height",        "1.0"},
        {"industrial.antenna",        "form",      "array",       "height",        "20.0"},
        {"light.garland",             "item",      "flag",        "count",         "3"},
        {"light.garland",             "item",      "flag",        "count",         "24"},
        {"light.garland",             "item",      "paper_lantern", "count",         "24"},
        {"light.garland",             "item",      "paper_lantern", "count",         "3"},
        {"light.garland",             "item",      "bulb",        "count",         "24"},
        {"light.garland",             "item",      "bulb",        "span",          "1.0"},
        {"light.garland",             "item",      "flag",        "span",          "24.0"},
        {"light.garland",             "item",      "bulb",        "sag",           "0.15"},
        {"light.garland",             "item",      "flag",        "sag",           "0.05"},
        {"traversal.rope_bridge",     "span",      "2.0",         "sag",           "0.1"},
        {"traversal.rope_bridge",     "span",      "16.0",        "sag",           "0.03"},
        {"traversal.rope_bridge",     "span",      "16.0",        "missing",       "0.15"},
        {"traversal.rope_bridge",     "width",     "3.0",         "plank_gap",     "0.04"},
        {"traversal.rope_bridge",     "width",     "1.0",         "plank_gap",     "0.01"},
        {"traversal.rope_bridge",     "rail_height", "1.5",         "span",          "2.0"},
        {"traversal.rope_bridge",     "rail_height", "0.6",         "span",          "10.0"},
        {"ruin.cracked_floor",        "fragments", "6",           "tilt",          "4.0"},
        {"ruin.cracked_floor",        "fragments", "16",          "missing",       "0.2"},
        {"ruin.cracked_floor",        "width",     "0.1",         "depth",         "64.0"},
        {"ruin.cracked_floor",        "thickness", "4.0",         "fragments",     "9"},
        {"ruin.cracked_floor",        "thickness", "0.01",        "fragments",     "16"},
        {"ruin.cracked_floor",        "tilt",      "4.0",         "thickness",     "0.05"},
        {"ruin.cracked_floor",        "shading",   "smooth",      "tilt",          "4.0"},
        {"harbour.boat",              "form",      "skiff",       "heel",          "25.0"},
        {"harbour.boat",              "form",      "barge",       "heel",          "25.0"},
        {"harbour.boat",              "form",      "rowboat",     "sheer",         "0.3"},
        {"harbour.boat",              "form",      "skiff",       "sheer",         "0.3"},
        {"harbour.boat",              "form",      "barge",       "sheer",         "0.3"},
        {"harbour.boat",              "form",      "rowboat",     "sheer",         "0.0"},
        {"harbour.boat",              "form",      "skiff",       "sheer",         "0.0"},
        {"harbour.boat",              "form",      "barge",       "sheer",         "0.0"},
        {"harbour.boat",              "form",      "rowboat",     "sleepers",      "none"},
        {"harbour.boat",              "form",      "skiff",       "sleepers",      "none"},
        {"harbour.boat",              "form",      "barge",       "sleepers",      "none"},
        {"harbour.boat",              "form",      "rowboat",     "thwarts",       "4"},
        {"harbour.boat",              "form",      "skiff",       "thwarts",       "0"},
        {"harbour.boat",              "form",      "barge",       "thwarts",       "4"},
        {"harbour.boat",              "form",      "rowboat",     "length",        "12.0"},
        {"harbour.boat",              "form",      "rowboat",     "length",        "2.0"},
        {"harbour.boat",              "form",      "skiff",       "length",        "2.0"},
        {"harbour.boat",              "form",      "barge",       "length",        "12.0"},
        {"harbour.boat",              "form",      "skiff",       "beam",          "4.0"},
        {"harbour.boat",              "form",      "skiff",       "beam",          "0.8"},
        {"harbour.boat",              "form",      "barge",       "beam",          "4.0"},
        {"harbour.boat",              "form",      "barge",       "beam",          "0.8"},
        {"harbour.boat",              "form",      "rowboat",     "beam",          "4.0"},
        {"harbour.boat",              "form",      "rowboat",     "beam",          "0.8"}
    };
    const auto apply = [](editor::Kit_parameter_values& values, const char* name, const char* text) -> bool {
        if (values.set_enum(name, text)) {
            return true;
        }
        const std::string_view view{text};
        if (view.find('.') == std::string_view::npos) {
            return values.set_int(name, std::stoi(std::string{view}));
        }
        return values.set_float(name, std::stof(std::string{view}));
    };
    for (const Form& form : forms) {
        editor::Kit_parameter_values values = defaults(get_shape(form.shape_id));
        ASSERT_TRUE(apply(values, form.first_name,  form.first_value))  << form.shape_id << " " << form.first_name;
        ASSERT_TRUE(apply(values, form.second_name, form.second_value)) << form.shape_id << " " << form.second_name;
        expect_form_texcoords(fmt::format("{} {} {} {} {}", form.shape_id, form.first_name, form.first_value, form.second_name, form.second_value), values);
        const editor::Kit_mesh_report mesh_report = editor::check_kit_shape(values);
        EXPECT_TRUE(mesh_report.is_valid()) << form.shape_id << " " << form.first_name << " " << form.first_value << " " << form.second_name << " " << form.second_value << ": " << (mesh_report.problems.empty() ? std::string{"none"} : mesh_report.problems.front());
    }
}

// The forms the defaults leave out of the machine parts: every enum option, the count extremes and the lengths that
// move a count.
TEST(Kit_texcoords, c5_forms)
{
    class Form
    {
    public:
        const char* shape_id;
        const char* first_name;
        const char* first_value;
        const char* second_name;
        const char* second_value;
    };
    const std::vector<Form> forms{
        {"machine.gear", "body", "solid", "teeth", "8"},
        {"machine.gear", "body", "web", "teeth", "40"},
        {"machine.gear", "body", "spokes", "spokes", "3"},
        {"machine.gear", "body", "spokes", "spokes", "8"},
        {"machine.gear", "body", "spokes", "teeth", "40"},
        {"machine.gear", "body", "web", "module", "0.2"},
        {"machine.gear", "body", "solid", "module", "0.005"},
        {"machine.gear", "body", "spokes", "face_width", "1.0"},
        {"machine.gear", "body", "web", "bore", "1.0"},
        {"machine.gear", "body", "solid", "face_width", "0.01"},
        {"machine.rack", "teeth", "4", "height", "1.0"},
        {"machine.rack", "teeth", "40", "module", "0.2"},
        {"machine.rack", "teeth", "4", "module", "0.005"},
        {"machine.rack", "face_width", "1.0", "height", "0.01"},
        {"machine.bolt", "thread_style", "helix", "head", "hex"},
        {"machine.bolt", "thread_style", "helix", "head", "socket"},
        {"machine.bolt", "thread_style", "helix", "head", "round"},
        {"machine.bolt", "thread_style", "helix", "head", "countersunk"},
        {"machine.bolt", "thread_style", "helix", "head", "none"},
        {"machine.bolt", "thread_style", "rings", "head", "hex"},
        {"machine.bolt", "thread_style", "rings", "head", "socket"},
        {"machine.bolt", "thread_style", "rings", "head", "round"},
        {"machine.bolt", "thread_style", "rings", "head", "countersunk"},
        {"machine.bolt", "thread_style", "rings", "head", "none"},
        {"machine.bolt", "turns", "4", "thread", "1.0"},
        {"machine.bolt", "turns", "40", "thread", "0.2"},
        {"machine.bolt", "turns", "40", "length", "4.0"},
        {"machine.bolt", "turns", "4", "length", "0.05"},
        {"machine.bolt", "diameter", "0.5", "length", "0.2"},
        {"machine.bolt", "diameter", "0.5", "length", "4.0"},
        {"machine.bolt", "diameter", "0.01", "length", "4.0"},
        {"machine.bolt", "diameter", "0.01", "length", "0.05"},
        {"machine.bolt", "diameter", "0.3", "turns", "40"},
        {"machine.bolt", "diameter", "0.5", "turns", "4"},
        {"machine.bolt", "thread", "0.2", "length", "0.05"},
        {"machine.bolt", "thread", "1.0", "turns", "40"},
        {"machine.bolt", "thread_style", "rings", "turns", "40"},
        {"machine.bolt", "thread_style", "rings", "diameter", "0.5"},
        {"machine.bolt", "thread_style", "rings", "length", "4.0"},
        {"machine.nut", "form", "square", "diameter", "0.5"},
        {"machine.nut", "form", "wing", "diameter", "0.01"},
        {"machine.nut", "form", "cap", "diameter", "0.5"},
        {"machine.nut", "form", "hex", "height", "0.5"},
        {"machine.nut", "form", "cap", "height", "0.005"},
        {"machine.nut", "form", "wing", "height", "0.5"},
        {"machine.nut", "form", "square", "height", "0.005"},
        {"machine.spring", "form", "compression", "coils", "3"},
        {"machine.spring", "form", "compression", "coils", "16"},
        {"machine.spring", "form", "extension", "coils", "3"},
        {"machine.spring", "form", "extension", "coils", "16"},
        {"machine.spring", "form", "torsion", "coils", "3"},
        {"machine.spring", "form", "torsion", "coils", "16"},
        {"machine.spring", "form", "compression", "diameter", "2.0"},
        {"machine.spring", "form", "extension", "wire", "0.04"},
        {"machine.spring", "form", "extension", "wire", "0.1"},
        {"machine.spring", "form", "torsion", "diameter", "0.04"},
        {"machine.spring", "form", "compression", "length", "4.0"},
        {"machine.spring", "form", "extension", "length", "4.0"},
        {"machine.spring", "form", "compression", "wire", "0.004"},
        {"machine.bearing", "form", "ball", "elements", "6"},
        {"machine.bearing", "form", "roller", "elements", "20"},
        {"machine.bearing", "form", "needle", "elements", "20"},
        {"machine.bearing", "form", "needle", "elements", "6"},
        {"machine.bearing", "form", "ball", "diameter", "4.0"},
        {"machine.bearing", "form", "roller", "bore", "2.0"},
        {"machine.bearing", "form", "needle", "width", "1.0"},
        {"machine.bearing", "form", "roller", "width", "0.01"},
        {"machine.bearing", "form", "ball", "diameter", "0.05"},
        {"machine.piston", "rings", "1", "height", "2.0"},
        {"machine.piston", "rings", "4", "height", "0.05"},
        {"machine.piston", "rings", "4", "diameter", "2.0"},
        {"machine.piston", "rings", "1", "diameter", "0.05"},
        {"machine.cam", "profile", "eccentric", "lift", "0.3"},
        {"machine.cam", "profile", "pear", "lift", "0.01"},
        {"machine.cam", "profile", "heart", "lift", "1.0"},
        {"machine.cam", "profile", "snail", "lift", "0.2"},
        {"machine.cam", "profile", "eccentric", "radius", "2.0"},
        {"machine.cam", "profile", "heart", "radius", "0.03"},
        {"machine.cam", "profile", "snail", "radius", "0.06"},
        {"machine.cam", "profile", "pear", "thickness", "1.0"},
        {"machine.cam", "profile", "pear", "bore", "1.0"},
        {"machine.cam", "profile", "snail", "bore", "0.01"},
        {"machine.cam", "profile", "snail", "lift", "1.0"},
        {"machine.cam", "profile", "snail", "radius", "0.03"},
        {"machine.connecting_rod", "length", "4.0", "thickness", "1.0"},
        {"machine.connecting_rod", "length", "0.1", "thickness", "0.01"},
        {"machine.connecting_rod", "small_bore", "1.0", "big_bore", "0.02"},
        {"machine.connecting_rod", "small_bore", "0.01", "big_bore", "1.0"},
        {"machine.crankshaft", "phase", "flat", "throws", "6"},
        {"machine.crankshaft", "phase", "cross", "throws", "6"},
        {"machine.crankshaft", "phase", "cross", "throws", "1"},
        {"machine.crankshaft", "phase", "flat", "stroke", "2.0"},
        {"machine.crankshaft", "phase", "cross", "stroke", "0.05"},
        {"machine.crankshaft", "phase", "flat", "journal", "1.0"},
        {"machine.crankshaft", "phase", "cross", "web", "0.5"},
        {"machine.follower", "form", "knife", "stem", "4.0"},
        {"machine.follower", "form", "roller", "stem", "0.05"},
        {"machine.follower", "form", "flat", "diameter", "0.5"},
        {"machine.follower", "form", "knife", "diameter", "0.5"},
        {"machine.follower", "form", "roller", "diameter", "0.01"},
        {"machine.follower", "form", "flat", "stem", "4.0"},
        {"machine.camshaft", "lobes", "1", "length", "8.0"},
        {"machine.camshaft", "lobes", "8", "length", "0.2"},
        {"machine.camshaft", "lobes", "8", "step", "180.0"},
        {"machine.camshaft", "lobes", "3", "step", "0.0"},
        {"machine.camshaft", "lift", "0.06", "radius", "0.02"},
        {"machine.camshaft", "lift", "0.005", "radius", "1.0"},
        {"machine.camshaft", "lift", "0.25", "radius", "0.06"},
        {"machine.camshaft", "lift", "0.5", "radius", "0.02"},
        {"machine.bevel_gear", "teeth", "8", "module", "0.2"},
        {"machine.bevel_gear", "teeth", "32", "module", "0.005"},
        {"machine.bevel_gear", "teeth", "8", "face_width", "1.0"},
        {"machine.bevel_gear", "teeth", "32", "face_width", "0.01"},
        {"machine.bevel_gear", "teeth", "16", "bore", "1.0"},
        {"machine.bevel_gear", "teeth", "16", "bore", "0.01"},
        {"machine.worm", "form", "worm", "starts", "1"},
        {"machine.worm", "form", "worm", "starts", "3"},
        {"machine.worm", "form", "worm", "turns", "2"},
        {"machine.worm", "form", "worm", "turns", "6"},
        {"machine.worm", "starts", "3", "turns", "6"},
        {"machine.worm", "starts", "2", "turns", "3"},
        {"machine.worm", "module", "0.2", "diameter", "0.8"},
        {"machine.worm", "module", "0.005", "diameter", "1.0"},
        {"machine.worm", "module", "0.2", "diameter", "1.0"},
        {"machine.worm", "module", "0.005", "diameter", "0.02"},
        {"machine.worm", "module", "0.04", "diameter", "0.1"},
        {"machine.worm", "form", "wheel", "teeth", "16"},
        {"machine.worm", "form", "wheel", "teeth", "40"},
        {"machine.worm", "form", "wheel", "module", "0.2"},
        {"machine.worm", "form", "wheel", "module", "0.005"},
        {"machine.worm", "form", "wheel", "diameter", "1.0"},
        {"machine.pulley", "form", "pulley", "grooves", "1"},
        {"machine.pulley", "form", "pulley", "grooves", "4"},
        {"machine.pulley", "form", "sprocket", "teeth", "8"},
        {"machine.pulley", "form", "sprocket", "teeth", "32"},
        {"machine.pulley", "form", "pulley", "diameter", "4.0"},
        {"machine.pulley", "form", "pulley", "width", "1.0"},
        {"machine.pulley", "form", "sprocket", "diameter", "0.08"},
        {"machine.pulley", "form", "sprocket", "width", "1.0"},
        {"machine.pulley", "form", "pulley", "width", "0.02"},
        {"machine.pulley", "form", "sprocket", "width", "0.02"},
        {"machine.pulley", "form", "pulley", "bore", "1.0"},
        {"machine.pulley", "form", "sprocket", "bore", "1.0"},
        {"machine.pulley", "form", "pulley", "diameter", "0.08"},
        {"machine.washer", "form", "flat", "diameter", "0.5"},
        {"machine.washer", "form", "lock", "diameter", "0.5"},
        {"machine.washer", "form", "toothed", "diameter", "0.5"},
        {"machine.washer", "form", "toothed", "teeth", "6"},
        {"machine.washer", "form", "toothed", "teeth", "16"},
        {"machine.washer", "form", "flat", "thickness", "0.1"},
        {"machine.washer", "form", "lock", "thickness", "0.03"},
        {"machine.washer", "form", "lock", "thickness", "0.002"},
        {"machine.washer", "form", "lock", "thickness", "0.05"},
        {"machine.washer", "form", "toothed", "thickness", "0.1"},
        {"machine.washer", "form", "toothed", "diameter", "0.01"},
        {"machine.washer", "form", "flat", "diameter", "0.01"},
        {"machine.cylinder", "fins", "0", "height", "4.0"},
        {"machine.cylinder", "fins", "10", "height", "0.1"},
        {"machine.cylinder", "fins", "10", "bore", "2.0"},
        {"machine.cylinder", "fins", "0", "bore", "0.05"},
        {"machine.cylinder", "fins", "6", "wall", "0.5"},
        {"machine.cylinder", "fins", "6", "wall", "0.01"},
        {"machine.pillow_block", "bolts", "two", "width", "4.0"},
        {"machine.pillow_block", "bolts", "four", "width", "0.1"},
        {"machine.pillow_block", "bolts", "four", "bore", "2.0"},
        {"machine.pillow_block", "bolts", "two", "bore", "0.02"},
        {"machine.pillow_block", "bolts", "two", "height", "2.0"},
        {"machine.pillow_block", "bolts", "four", "height", "0.05"},
        {"machine.pillow_block", "bolts", "four", "depth", "1.0"},
        {"machine.pillow_block", "bolts", "two", "depth", "0.03"}
    };
    const auto apply = [](editor::Kit_parameter_values& values, const char* name, const char* text) -> bool {
        if (values.set_enum(name, text)) {
            return true;
        }
        const std::string_view view{text};
        if (view.find('.') == std::string_view::npos) {
            return values.set_int(name, std::stoi(std::string{view}));
        }
        return values.set_float(name, std::stof(std::string{view}));
    };
    for (const Form& form : forms) {
        editor::Kit_parameter_values values = defaults(get_shape(form.shape_id));
        ASSERT_TRUE(apply(values, form.first_name,  form.first_value))  << form.shape_id << " " << form.first_name;
        ASSERT_TRUE(apply(values, form.second_name, form.second_value)) << form.shape_id << " " << form.second_name;
        expect_form_texcoords(fmt::format("{} {} {} {} {}", form.shape_id, form.first_name, form.first_value, form.second_name, form.second_value), values);
        const editor::Kit_mesh_report mesh_report = editor::check_kit_shape(values);
        EXPECT_TRUE(mesh_report.is_valid()) << form.shape_id << " " << form.first_name << " " << form.first_value << " " << form.second_name << " " << form.second_value << ": " << (mesh_report.problems.empty() ? std::string{"none"} : mesh_report.problems.front());
    }
}

// The forms the defaults leave out of the window wall, pediment, platform, timber bay, railing and stairs: every enum
// option, the count and length extremes, and the smooth shading of a faceted shape.
TEST(Kit_texcoords, c6_forms)
{
    class Form
    {
    public:
        const char*                                            shape_id;
        std::vector<std::pair<const char*, const char*>>       values;
    };
    const std::vector<Form> forms{
        {"architecture.window_wall", {{"head", "flat"}, {"mullions", "4"}, {"transoms", "3"}}},
        {"architecture.window_wall", {{"head", "round"}, {"mullions", "4"}, {"transoms", "3"}}},
        {"architecture.window_wall", {{"head", "pointed"}, {"mullions", "3"}, {"transoms", "2"}}},
        {"architecture.window_wall", {{"head", "round"}, {"mullions", "1"}, {"transoms", "1"}}},
        {"architecture.window_wall", {{"head", "pointed"}, {"mullions", "2"}, {"transoms", "3"}}},
        {"architecture.window_wall", {{"head", "round"}, {"segments", "4"}}},
        {"architecture.window_wall", {{"head", "pointed"}, {"segments", "32"}}},
        {"architecture.window_wall", {{"head", "round"}, {"segments", "7"}}},
        {"architecture.window_wall", {{"head", "round"}, {"opening_width", "0.9"}, {"opening_height", "1.2"}}},
        {"architecture.window_wall", {{"head", "pointed"}, {"opening_width", "0.9"}, {"opening_height", "1.2"}, {"segments", "4"}}},
        {"architecture.window_wall", {{"head", "flat"}, {"thickness", "0.02"}}},
        {"architecture.window_wall", {{"head", "round"}, {"thickness", "4.0"}}},
        {"architecture.window_wall", {{"head", "pointed"}, {"thickness", "0.02"}}},
        {"architecture.window_wall", {{"head", "pointed"}, {"thickness", "4.0"}}},
        {"architecture.window_wall", {{"head", "flat"}, {"thickness", "4.0"}}},
        {"architecture.window_wall", {{"head", "flat"}, {"sill_height", "0.1"}}},
        {"architecture.window_wall", {{"head", "round"}, {"sill_height", "0.1"}}},
        {"architecture.window_wall", {{"head", "pointed"}, {"sill_height", "2.0"}, {"height", "6.0"}}},
        {"architecture.window_wall", {{"head", "round"}, {"opening_width", "0.3"}, {"opening_height", "0.3"}}},
        {"architecture.window_wall", {{"head", "pointed"}, {"opening_width", "0.3"}, {"opening_height", "6.0"}, {"height", "8.0"}}},
        {"architecture.window_wall", {{"head", "flat"}, {"opening_width", "4.0"}, {"length", "6.0"}}},
        {"architecture.window_wall", {{"head", "round"}, {"opening_width", "4.0"}, {"length", "8.0"}, {"opening_height", "5.0"}, {"height", "8.0"}}},
        {"architecture.window_wall", {{"head", "pointed"}, {"opening_width", "2.0"}, {"length", "64.0"}, {"height", "32.0"}, {"opening_height", "6.0"}}},
        {"architecture.window_wall", {{"head", "round"}, {"length", "2.0"}, {"opening_width", "1.0"}, {"height", "2.5"}}},
        {"architecture.window_wall", {{"head", "flat"}, {"length", "64.0"}, {"height", "32.0"}}},
        {"architecture.window_wall", {{"head", "round"}, {"opening_width", "1.5"}, {"opening_height", "0.8"}, {"sill_height", "0.2"}, {"mullions", "4"}}},
        {"architecture.pediment", {{"dentils", "0"}, {"pitch", "8.0"}}},
        {"architecture.pediment", {{"dentils", "16"}, {"pitch", "45.0"}}},
        {"architecture.pediment", {{"dentils", "16"}, {"width", "1.0"}}},
        {"architecture.pediment", {{"dentils", "3"}, {"width", "64.0"}, {"depth", "8.0"}}},
        {"architecture.pediment", {{"depth", "0.1"}, {"recess", "0.5"}}},
        {"architecture.pediment", {{"depth", "8.0"}, {"recess", "0.01"}}},
        {"architecture.pediment", {{"pitch", "45.0"}, {"width", "64.0"}}},
        {"architecture.pediment", {{"pitch", "8.0"}, {"width", "1.0"}, {"depth", "0.1"}}},
        {"architecture.pediment", {{"pitch", "45.0"}, {"width", "1.0"}, {"depth", "8.0"}, {"dentils", "16"}}},
        {"architecture.stepped_platform", {{"tiers", "1"}, {"tier_rise", "4.0"}}},
        {"architecture.stepped_platform", {{"tiers", "9"}, {"tier_rise", "0.05"}}},
        {"architecture.stepped_platform", {{"tiers", "9"}, {"tier_inset", "8.0"}}},
        {"architecture.stepped_platform", {{"tiers", "5"}, {"width", "0.5"}, {"depth", "64.0"}}},
        {"architecture.stepped_platform", {{"tiers", "2"}, {"width", "64.0"}, {"depth", "0.5"}}},
        {"architecture.stepped_platform", {{"tiers", "9"}, {"width", "0.5"}, {"depth", "0.5"}, {"tier_inset", "0.05"}}},
        {"architecture.stepped_platform", {{"tiers", "3"}, {"tier_rise", "0.05"}, {"tier_inset", "0.05"}}},
        {"architecture.timber_bay", {{"infill", "open"}, {"panels", "1"}}},
        {"architecture.timber_bay", {{"infill", "shoji"}, {"panels", "1"}, {"rails", "0"}}},
        {"architecture.timber_bay", {{"infill", "shoji"}, {"panels", "3"}, {"rails", "2"}}},
        {"architecture.timber_bay", {{"infill", "plaster"}, {"panels", "3"}, {"rails", "0"}}},
        {"architecture.timber_bay", {{"infill", "plaster"}, {"panels", "1"}, {"rails", "2"}}},
        {"architecture.timber_bay", {{"infill", "half"}, {"panels", "3"}, {"rails", "2"}}},
        {"architecture.timber_bay", {{"infill", "half"}, {"panels", "1"}, {"rails", "0"}}},
        {"architecture.timber_bay", {{"infill", "shoji"}, {"length", "16.0"}, {"height", "8.0"}, {"panels", "3"}}},
        {"architecture.timber_bay", {{"infill", "plaster"}, {"length", "0.5"}, {"height", "1.0"}, {"post_width", "0.4"}}},
        {"architecture.timber_bay", {{"infill", "shoji"}, {"post_width", "0.06"}, {"length", "16.0"}}},
        {"architecture.timber_bay", {{"infill", "half"}, {"length", "0.5"}, {"post_width", "0.06"}}},
        {"architecture.railing", {{"style", "rail"}, {"infill", "1"}}},
        {"architecture.railing", {{"style", "rail"}, {"infill", "8"}}},
        {"architecture.railing", {{"style", "picket"}, {"infill", "1"}}},
        {"architecture.railing", {{"style", "picket"}, {"infill", "8"}}},
        {"architecture.railing", {{"style", "balustrade"}, {"infill", "1"}}},
        {"architecture.railing", {{"style", "balustrade"}, {"infill", "8"}}},
        {"architecture.railing", {{"style", "lattice"}, {"infill", "1"}}},
        {"architecture.railing", {{"style", "lattice"}, {"infill", "8"}}},
        {"architecture.railing", {{"style", "balustrade"}, {"length", "16.0"}, {"bay_length", "0.5"}}},
        {"architecture.railing", {{"style", "lattice"}, {"length", "16.0"}, {"bay_length", "0.5"}}},
        {"architecture.railing", {{"style", "picket"}, {"length", "0.5"}, {"bay_length", "8.0"}}},
        {"architecture.railing", {{"style", "rail"}, {"post_width", "0.3"}, {"height", "2.0"}}},
        {"architecture.railing", {{"style", "picket"}, {"post_width", "0.04"}, {"height", "0.4"}}},
        {"architecture.railing", {{"style", "balustrade"}, {"post_width", "0.3"}, {"height", "0.4"}}},
        {"architecture.railing", {{"style", "lattice"}, {"post_width", "0.04"}, {"height", "2.0"}}},
        {"architecture.stairs", {{"form", "walled"}, {"rise", "0.2"}}},
        {"architecture.stairs", {{"form", "walled"}, {"rise", "12.0"}}},
        {"architecture.stairs", {{"form", "l_landing"}, {"rise", "1.5"}}},
        {"architecture.stairs", {{"form", "l_landing"}, {"rise", "12.0"}}},
        {"architecture.stairs", {{"form", "u_landing"}, {"rise", "1.5"}}},
        {"architecture.stairs", {{"form", "u_landing"}, {"rise", "12.0"}}},
        {"architecture.stairs", {{"form", "walled"}, {"width", "0.3"}}},
        {"architecture.stairs", {{"form", "walled"}, {"width", "8.0"}}},
        {"architecture.stairs", {{"form", "l_landing"}, {"width", "8.0"}}},
        {"architecture.stairs", {{"form", "u_landing"}, {"width", "0.3"}}},
        {"architecture.stairs", {{"form", "u_landing"}, {"width", "8.0"}}},
        {"architecture.stairs", {{"form", "walled"}, {"wall_height", "0.05"}}},
        {"architecture.stairs", {{"form", "walled"}, {"wall_height", "1.5"}}},
        {"architecture.stairs", {{"form", "l_landing"}, {"wall_height", "1.5"}}},
        {"architecture.stairs", {{"form", "u_landing"}, {"wall_height", "0.05"}}},
        {"architecture.stairs", {{"form", "walled"}, {"step_rise_limit", "1.0"}, {"rise", "1.5"}}},
        {"architecture.stairs", {{"form", "walled"}, {"step_rise_limit", "0.05"}, {"rise", "2.0"}}},
        {"architecture.stairs", {{"form", "u_landing"}, {"step_rise_limit", "0.05"}, {"rise", "3.0"}}},
        {"architecture.stairs", {{"form", "l_landing"}, {"step_rise_limit", "1.0"}, {"rise", "12.0"}}},
        {"architecture.spiral_stairs", {{"turn", "left"}}},
        {"architecture.spiral_stairs", {{"turn", "right"}}},
        {"architecture.spiral_stairs", {{"turn", "left"}, {"rise", "12.0"}}},
        {"architecture.spiral_stairs", {{"turn", "right"}, {"rise", "0.2"}}},
        {"architecture.spiral_stairs", {{"turn", "left"}, {"radius", "4.0"}}},
        {"architecture.spiral_stairs", {{"turn", "right"}, {"radius", "0.6"}}},
        {"architecture.spiral_stairs", {{"turn", "left"}, {"newel_width", "1.0"}}},
        {"architecture.spiral_stairs", {{"turn", "right"}, {"newel_width", "0.1"}}},
        {"architecture.spiral_stairs", {{"turn", "left"}, {"radius", "4.0"}, {"newel_width", "0.1"}, {"rise", "12.0"}}},
        {"architecture.spiral_stairs", {{"turn", "right"}, {"radius", "0.6"}, {"newel_width", "0.3"}, {"step_rise_limit", "0.4"}}},
        {"architecture.window_wall", {{"head", "flat"}, {"mullions", "4"}, {"transoms", "3"}, {"shading", "smooth"}}},
        {"architecture.window_wall", {{"head", "round"}, {"mullions", "1"}, {"transoms", "1"}, {"shading", "smooth"}}},
        {"architecture.window_wall", {{"head", "pointed"}, {"segments", "32"}, {"shading", "smooth"}}},
        {"architecture.window_wall", {{"head", "round"}, {"thickness", "4.0"}, {"shading", "smooth"}}},
        {"architecture.window_wall", {{"head", "flat"}, {"thickness", "4.0"}, {"shading", "smooth"}}},
        {"architecture.window_wall", {{"head", "pointed"}, {"sill_height", "2.0"}, {"height", "6.0"}, {"shading", "smooth"}}},
        {"architecture.window_wall", {{"head", "flat"}, {"opening_width", "4.0"}, {"length", "6.0"}, {"shading", "smooth"}}},
        {"architecture.window_wall", {{"head", "round"}, {"length", "2.0"}, {"opening_width", "1.0"}, {"height", "2.5"}, {"shading", "smooth"}}},
        {"architecture.pediment", {{"dentils", "0"}, {"pitch", "8.0"}, {"shading", "smooth"}}},
        {"architecture.pediment", {{"dentils", "3"}, {"width", "64.0"}, {"depth", "8.0"}, {"shading", "smooth"}}},
        {"architecture.pediment", {{"pitch", "45.0"}, {"width", "64.0"}, {"shading", "smooth"}}},
        {"architecture.stepped_platform", {{"tiers", "1"}, {"tier_rise", "4.0"}, {"shading", "smooth"}}},
        {"architecture.stepped_platform", {{"tiers", "5"}, {"width", "0.5"}, {"depth", "64.0"}, {"shading", "smooth"}}},
        {"architecture.stepped_platform", {{"tiers", "3"}, {"tier_rise", "0.05"}, {"tier_inset", "0.05"}, {"shading", "smooth"}}},
        {"architecture.timber_bay", {{"infill", "shoji"}, {"panels", "3"}, {"rails", "2"}, {"shading", "smooth"}}},
        {"architecture.timber_bay", {{"infill", "half"}, {"panels", "3"}, {"rails", "2"}, {"shading", "smooth"}}},
        {"architecture.timber_bay", {{"infill", "plaster"}, {"length", "0.5"}, {"height", "1.0"}, {"post_width", "0.4"}, {"shading", "smooth"}}},
        {"architecture.railing", {{"style", "rail"}, {"infill", "1"}, {"shading", "smooth"}}},
        {"architecture.railing", {{"style", "picket"}, {"infill", "8"}, {"shading", "smooth"}}},
        {"architecture.railing", {{"style", "lattice"}, {"infill", "1"}, {"shading", "smooth"}}},
        {"architecture.railing", {{"style", "lattice"}, {"length", "16.0"}, {"bay_length", "0.5"}, {"shading", "smooth"}}},
        {"architecture.railing", {{"style", "picket"}, {"post_width", "0.04"}, {"height", "0.4"}, {"shading", "smooth"}}},
        {"architecture.stairs", {{"form", "walled"}, {"rise", "0.2"}, {"shading", "smooth"}}},
        {"architecture.stairs", {{"form", "l_landing"}, {"rise", "12.0"}, {"shading", "smooth"}}},
        {"architecture.stairs", {{"form", "walled"}, {"width", "0.3"}, {"shading", "smooth"}}},
        {"architecture.stairs", {{"form", "u_landing"}, {"width", "0.3"}, {"shading", "smooth"}}},
        {"architecture.stairs", {{"form", "walled"}, {"wall_height", "1.5"}, {"shading", "smooth"}}},
        {"architecture.stairs", {{"form", "walled"}, {"step_rise_limit", "1.0"}, {"rise", "1.5"}, {"shading", "smooth"}}},
        {"architecture.stairs", {{"form", "l_landing"}, {"step_rise_limit", "1.0"}, {"rise", "12.0"}, {"shading", "smooth"}}},
        {"architecture.spiral_stairs", {{"turn", "left"}, {"rise", "12.0"}, {"shading", "smooth"}}},
        {"architecture.spiral_stairs", {{"turn", "right"}, {"radius", "0.6"}, {"shading", "smooth"}}},
        {"architecture.spiral_stairs", {{"turn", "left"}, {"radius", "4.0"}, {"newel_width", "0.1"}, {"rise", "12.0"}, {"shading", "smooth"}}}
    };
    const auto apply = [](editor::Kit_parameter_values& values, const char* name, const char* text) -> bool {
        if (values.set_enum(name, text)) {
            return true;
        }
        const std::string_view view{text};
        if (view.find('.') == std::string_view::npos) {
            return values.set_int(name, std::stoi(std::string{view}));
        }
        return values.set_float(name, std::stof(std::string{view}));
    };
    for (const Form& form : forms) {
        editor::Kit_parameter_values values = defaults(get_shape(form.shape_id));
        std::string                  label  = form.shape_id;
        for (const std::pair<const char*, const char*>& value : form.values) {
            ASSERT_TRUE(apply(values, value.first, value.second)) << form.shape_id << " " << value.first;
            label += fmt::format(" {}={}", value.first, value.second);
        }
        expect_form_texcoords(label, values);
        const editor::Kit_mesh_report mesh_report = editor::check_kit_shape(values);
        EXPECT_TRUE(mesh_report.is_valid()) << label << ": " << (mesh_report.problems.empty() ? std::string{"none"} : mesh_report.problems.front());
    }
}

// The forms the defaults leave out of the bridge deck, buttress, log, shell, blocky tree and stone lantern: every enum
// option, the count and length extremes, and the smooth shading of a faceted shape. The limits left out are listed under
// C7 in doc/plans/level_kit_texcoords.md.
TEST(Kit_texcoords, c7_forms)
{
    class Form
    {
    public:
        const char*                                            shape_id;
        std::vector<std::pair<const char*, const char*>>       values;
    };
    const std::vector<Form> forms{
        {"architecture.bridge_deck", {{"supports", "none"}, {"parapet", "none"}, {"shading", "smooth"}}},
        {"architecture.bridge_deck", {{"supports", "none"}, {"parapet", "open"}}},
        {"architecture.bridge_deck", {{"supports", "piers"}, {"parapet", "solid"}}},
        {"architecture.bridge_deck", {{"supports", "arched"}, {"parapet", "none"}, {"shading", "smooth"}}},
        {"architecture.bridge_deck", {{"supports", "arched"}, {"parapet", "open"}}},
        {"architecture.bridge_deck", {{"supports", "arched"}, {"spans", "1"}}},
        {"architecture.bridge_deck", {{"supports", "piers"}, {"spans", "2"}, {"shading", "smooth"}}},
        {"architecture.bridge_deck", {{"supports", "none"}, {"spans", "2"}}},
        {"architecture.bridge_deck", {{"supports", "arched"}, {"spans", "3"}}},
        {"architecture.bridge_deck", {{"supports", "piers"}, {"spans", "4"}, {"shading", "smooth"}}},
        {"architecture.bridge_deck", {{"supports", "none"}, {"spans", "4"}}},
        {"architecture.bridge_deck", {{"courses", "1"}, {"length", "32.0"}}},
        {"architecture.bridge_deck", {{"courses", "16"}, {"length", "32.0"}}},
        {"architecture.bridge_deck", {{"length", "32.0"}, {"spans", "4"}}},
        {"architecture.bridge_deck", {{"width", "1.2"}}},
        {"architecture.bridge_deck", {{"width", "8.0"}, {"spans", "4"}, {"length", "32.0"}, {"shading", "smooth"}}},
        {"architecture.bridge_deck", {{"height", "16.0"}}},
        {"architecture.bridge_deck", {{"thickness", "0.1"}}},
        {"architecture.bridge_deck", {{"parapet_height", "0.2"}, {"shading", "smooth"}}},
        {"architecture.bridge_deck", {{"parapet_height", "1.5"}, {"parapet", "open"}}},
        {"architecture.bridge_deck", {{"width", "1.2"}, {"parapet", "open"}}},
        {"architecture.bridge_deck", {{"supports", "none"}, {"thickness", "1.0"}, {"shading", "smooth"}}},
        {"architecture.bridge_deck", {{"supports", "arched"}, {"length", "1.0"}, {"spans", "1"}, {"height", "0.5"}}},
        {"architecture.buttress", {{"cap", "weathered"}, {"steps", "1"}, {"shading", "smooth"}}},
        {"architecture.buttress", {{"cap", "weathered"}, {"steps", "3"}}},
        {"architecture.buttress", {{"cap", "weathered"}, {"height", "1.0"}, {"depth", "0.3"}, {"width", "0.2"}}},
        {"architecture.buttress", {{"cap", "weathered"}, {"height", "1.0"}, {"depth", "6.0"}, {"width", "0.2"}, {"shading", "smooth"}}},
        {"architecture.buttress", {{"cap", "weathered"}, {"height", "16.0"}, {"depth", "0.3"}, {"width", "0.2"}}},
        {"architecture.buttress", {{"cap", "weathered"}, {"height", "16.0"}, {"depth", "6.0"}, {"width", "0.2"}}},
        {"architecture.buttress", {{"cap", "weathered"}, {"steps", "4"}, {"height", "1.0"}, {"depth", "0.3"}, {"width", "3.0"}, {"shading", "smooth"}}},
        {"architecture.buttress", {{"cap", "gabled"}, {"steps", "1"}}},
        {"architecture.buttress", {{"cap", "gabled"}, {"steps", "3"}}},
        {"architecture.buttress", {{"cap", "gabled"}, {"height", "1.0"}, {"depth", "0.3"}, {"width", "0.2"}, {"shading", "smooth"}}},
        {"architecture.buttress", {{"cap", "gabled"}, {"height", "1.0"}, {"depth", "6.0"}, {"width", "0.2"}}},
        {"architecture.buttress", {{"cap", "gabled"}, {"height", "16.0"}, {"depth", "0.3"}, {"width", "0.2"}}},
        {"architecture.buttress", {{"cap", "gabled"}, {"height", "16.0"}, {"depth", "6.0"}, {"width", "0.2"}, {"shading", "smooth"}}},
        {"architecture.buttress", {{"cap", "gabled"}, {"steps", "4"}, {"height", "1.0"}, {"depth", "0.3"}, {"width", "3.0"}}},
        {"architecture.buttress", {{"cap", "pinnacle"}, {"steps", "1"}}},
        {"architecture.buttress", {{"cap", "pinnacle"}, {"steps", "3"}, {"shading", "smooth"}}},
        {"architecture.buttress", {{"cap", "pinnacle"}, {"height", "1.0"}, {"depth", "0.3"}, {"width", "0.2"}}},
        {"architecture.buttress", {{"cap", "pinnacle"}, {"height", "1.0"}, {"depth", "6.0"}, {"width", "0.2"}}},
        {"architecture.buttress", {{"cap", "pinnacle"}, {"height", "16.0"}, {"depth", "0.3"}, {"width", "0.2"}, {"shading", "smooth"}}},
        {"architecture.buttress", {{"cap", "pinnacle"}, {"height", "16.0"}, {"depth", "6.0"}, {"width", "0.2"}}},
        {"architecture.buttress", {{"cap", "pinnacle"}, {"steps", "4"}, {"height", "1.0"}, {"depth", "0.3"}, {"width", "3.0"}}},
        {"nature.log", {{"form", "log"}, {"stubs", "0"}, {"segments", "6"}, {"shading", "smooth"}}},
        {"nature.log", {{"form", "log"}, {"stubs", "0"}, {"segments", "10"}}},
        {"nature.log", {{"form", "log"}, {"stubs", "0"}, {"segments", "14"}}},
        {"nature.log", {{"form", "log"}, {"stubs", "1"}, {"segments", "6"}, {"shading", "smooth"}}},
        {"nature.log", {{"form", "log"}, {"stubs", "1"}, {"segments", "10"}}},
        {"nature.log", {{"form", "log"}, {"stubs", "1"}, {"segments", "14"}}},
        {"nature.log", {{"form", "log"}, {"stubs", "4"}, {"segments", "6"}, {"shading", "smooth"}}},
        {"nature.log", {{"form", "log"}, {"stubs", "4"}, {"segments", "10"}}},
        {"nature.log", {{"form", "log"}, {"stubs", "4"}, {"segments", "14"}}},
        {"nature.log", {{"form", "log"}, {"length", "0.3"}, {"shading", "smooth"}}},
        {"nature.log", {{"form", "log"}, {"length", "0.5"}}},
        {"nature.log", {{"form", "log"}, {"length", "4.0"}}},
        {"nature.log", {{"form", "log"}, {"length", "8.0"}, {"shading", "smooth"}}},
        {"nature.log", {{"form", "log"}, {"width", "0.1"}}},
        {"nature.log", {{"form", "log"}, {"width", "0.2"}}},
        {"nature.log", {{"form", "log"}, {"width", "0.8"}, {"shading", "smooth"}}},
        {"nature.log", {{"form", "log"}, {"bend", "0.0"}}},
        {"nature.log", {{"form", "log"}, {"bend", "0.6"}}},
        {"nature.log", {{"form", "log"}, {"length", "8.0"}, {"width", "0.1"}, {"stubs", "4"}, {"segments", "14"}, {"shading", "smooth"}}},
        {"nature.log", {{"form", "stump"}, {"stubs", "0"}, {"segments", "6"}}},
        {"nature.log", {{"form", "stump"}, {"stubs", "0"}, {"segments", "10"}}},
        {"nature.log", {{"form", "stump"}, {"stubs", "1"}, {"segments", "6"}, {"shading", "smooth"}}},
        {"nature.log", {{"form", "stump"}, {"stubs", "1"}, {"segments", "10"}}},
        {"nature.log", {{"form", "stump"}, {"stubs", "4"}, {"segments", "6"}}},
        {"nature.log", {{"form", "stump"}, {"stubs", "4"}, {"segments", "10"}, {"shading", "smooth"}}},
        {"nature.log", {{"form", "stump"}, {"width", "0.2"}}},
        {"nature.log", {{"form", "stump"}, {"bend", "0.0"}}},
        {"nature.log", {{"form", "stump"}, {"bend", "0.6"}, {"shading", "smooth"}}},
        {"nature.log", {{"form", "stump"}, {"length", "0.5"}, {"width", "0.2"}}},
        {"nature.log", {{"form", "stump"}, {"length", "0.5"}, {"width", "0.4"}, {"shading", "smooth"}}},
        {"nature.log", {{"form", "stump"}, {"length", "1.0"}, {"width", "0.4"}}},
        {"nature.log", {{"form", "stump"}, {"length", "1.0"}, {"width", "0.8"}}},
        {"nature.log", {{"form", "stump"}, {"length", "2.0"}, {"width", "0.8"}, {"shading", "smooth"}}},
        {"nature.log", {{"form", "stump"}, {"length", "4.0"}, {"width", "0.8"}}},
        {"nature.log", {{"form", "stump"}, {"segments", "6"}, {"seed", "3"}}},
        {"nature.log", {{"form", "stump"}, {"segments", "8"}, {"seed", "2"}}},
        {"nature.log", {{"form", "stump"}, {"segments", "12"}, {"seed", "1"}}},
        {"nature.log", {{"form", "log"}, {"length", "1.0"}, {"width", "0.8"}}},
        {"nature.log", {{"form", "log"}, {"length", "1.0"}, {"width", "2.0"}, {"shading", "smooth"}}},
        {"nature.log", {{"form", "log"}, {"length", "2.0"}, {"width", "2.0"}}},
        {"nature.shell", {{"form", "conch"}, {"ribs", "5"}, {"shading", "smooth"}}},
        {"nature.shell", {{"form", "conch"}, {"ribs", "6"}}},
        {"nature.shell", {{"form", "conch"}, {"ribs", "7"}}},
        {"nature.shell", {{"form", "conch"}, {"ribs", "8"}, {"shading", "smooth"}}},
        {"nature.shell", {{"form", "conch"}, {"ribs", "9"}}},
        {"nature.shell", {{"form", "conch"}, {"ribs", "10"}}},
        {"nature.shell", {{"form", "conch"}, {"ribs", "11"}, {"shading", "smooth"}}},
        {"nature.shell", {{"form", "conch"}, {"ribs", "12"}}},
        {"nature.shell", {{"form", "conch"}, {"size", "0.05"}}},
        {"nature.shell", {{"form", "conch"}, {"size", "0.05"}, {"ribs", "12"}, {"seed", "3"}, {"shading", "smooth"}}},
        {"nature.shell", {{"form", "conch"}, {"size", "0.05"}, {"ribs", "5"}, {"seed", "5"}}},
        {"nature.shell", {{"form", "conch"}, {"size", "0.1"}}},
        {"nature.shell", {{"form", "conch"}, {"size", "0.1"}, {"ribs", "12"}, {"seed", "3"}, {"shading", "smooth"}}},
        {"nature.shell", {{"form", "conch"}, {"size", "0.1"}, {"ribs", "5"}, {"seed", "5"}}},
        {"nature.shell", {{"form", "conch"}, {"size", "0.6"}}},
        {"nature.shell", {{"form", "conch"}, {"size", "0.6"}, {"ribs", "12"}, {"seed", "3"}, {"shading", "smooth"}}},
        {"nature.shell", {{"form", "conch"}, {"size", "0.6"}, {"ribs", "5"}, {"seed", "5"}}},
        {"nature.shell", {{"form", "conch"}, {"size", "1.0"}}},
        {"nature.shell", {{"form", "conch"}, {"size", "1.0"}, {"ribs", "12"}, {"seed", "3"}, {"shading", "smooth"}}},
        {"nature.shell", {{"form", "conch"}, {"size", "1.0"}, {"ribs", "5"}, {"seed", "5"}}},
        {"nature.shell", {{"form", "conch"}, {"size", "2.0"}}},
        {"nature.shell", {{"form", "conch"}, {"size", "2.0"}, {"ribs", "12"}, {"seed", "3"}, {"shading", "smooth"}}},
        {"nature.shell", {{"form", "conch"}, {"size", "2.0"}, {"ribs", "5"}, {"seed", "5"}}},
        {"nature.shell", {{"form", "conch"}, {"seed", "0"}}},
        {"nature.shell", {{"form", "conch"}, {"seed", "2"}, {"shading", "smooth"}}},
        {"nature.shell", {{"form", "conch"}, {"seed", "3"}}},
        {"nature.shell", {{"form", "conch"}, {"seed", "5"}}},
        {"nature.shell", {{"form", "conch"}, {"seed", "7"}, {"shading", "smooth"}}},
        {"nature.shell", {{"form", "conch"}, {"ribs", "11"}, {"seed", "1"}}},
        {"nature.shell", {{"form", "conch"}, {"ribs", "12"}, {"seed", "6"}}},
        {"nature.shell", {{"form", "conch"}, {"ribs", "5"}, {"seed", "7"}, {"shading", "smooth"}}},
        {"nature.shell", {{"form", "scallop"}, {"ribs", "5"}}},
        {"nature.shell", {{"form", "scallop"}, {"ribs", "6"}}},
        {"nature.shell", {{"form", "scallop"}, {"ribs", "7"}, {"shading", "smooth"}}},
        {"nature.shell", {{"form", "scallop"}, {"ribs", "8"}}},
        {"nature.shell", {{"form", "scallop"}, {"ribs", "9"}}},
        {"nature.shell", {{"form", "scallop"}, {"ribs", "10"}, {"shading", "smooth"}}},
        {"nature.shell", {{"form", "scallop"}, {"ribs", "11"}}},
        {"nature.shell", {{"form", "scallop"}, {"ribs", "12"}}},
        {"nature.shell", {{"form", "scallop"}, {"size", "0.05"}, {"shading", "smooth"}}},
        {"nature.shell", {{"form", "scallop"}, {"size", "0.05"}, {"ribs", "5"}, {"seed", "5"}}},
        {"nature.shell", {{"form", "scallop"}, {"size", "0.1"}}},
        {"nature.shell", {{"form", "scallop"}, {"size", "0.1"}, {"ribs", "5"}, {"seed", "5"}, {"shading", "smooth"}}},
        {"nature.shell", {{"form", "scallop"}, {"size", "0.6"}}},
        {"nature.shell", {{"form", "scallop"}, {"size", "0.6"}, {"ribs", "5"}, {"seed", "5"}}},
        {"nature.shell", {{"form", "scallop"}, {"size", "1.0"}, {"shading", "smooth"}}},
        {"nature.shell", {{"form", "scallop"}, {"size", "1.0"}, {"ribs", "5"}, {"seed", "5"}}},
        {"nature.shell", {{"form", "scallop"}, {"size", "2.0"}}},
        {"nature.shell", {{"form", "scallop"}, {"size", "2.0"}, {"ribs", "5"}, {"seed", "5"}, {"shading", "smooth"}}},
        {"nature.shell", {{"form", "scallop"}, {"seed", "0"}}},
        {"nature.shell", {{"form", "scallop"}, {"seed", "2"}}},
        {"nature.shell", {{"form", "scallop"}, {"seed", "3"}, {"shading", "smooth"}}},
        {"nature.shell", {{"form", "scallop"}, {"seed", "5"}}},
        {"nature.shell", {{"form", "scallop"}, {"seed", "7"}}},
        {"nature.shell", {{"form", "scallop"}, {"ribs", "11"}, {"seed", "5"}, {"shading", "smooth"}}},
        {"nature.shell", {{"form", "scallop"}, {"ribs", "12"}, {"seed", "1"}, {"shading", "smooth"}}},
        {"nature.shell", {{"form", "scallop"}, {"ribs", "12"}, {"seed", "2"}, {"shading", "smooth"}}},
        {"nature.shell", {{"form", "scallop"}, {"ribs", "12"}, {"seed", "4"}, {"shading", "smooth"}}},
        {"nature.shell", {{"form", "starfish"}, {"ribs", "5"}, {"shading", "smooth"}}},
        {"nature.shell", {{"form", "starfish"}, {"ribs", "6"}}},
        {"nature.shell", {{"form", "starfish"}, {"ribs", "7"}}},
        {"nature.shell", {{"form", "starfish"}, {"ribs", "8"}, {"shading", "smooth"}}},
        {"nature.shell", {{"form", "starfish"}, {"ribs", "10"}}},
        {"nature.shell", {{"form", "starfish"}, {"ribs", "10"}, {"size", "2.0"}, {"shading", "smooth"}}},
        {"nature.shell", {{"form", "starfish"}, {"ribs", "11"}}},
        {"nature.shell", {{"form", "starfish"}, {"ribs", "12"}, {"shading", "smooth"}}},
        {"nature.shell", {{"form", "starfish"}, {"size", "0.05"}}},
        {"nature.shell", {{"form", "starfish"}, {"size", "0.05"}, {"ribs", "12"}, {"seed", "3"}}},
        {"nature.shell", {{"form", "starfish"}, {"size", "0.05"}, {"ribs", "5"}, {"seed", "5"}, {"shading", "smooth"}}},
        {"nature.shell", {{"form", "starfish"}, {"size", "0.1"}}},
        {"nature.shell", {{"form", "starfish"}, {"size", "0.1"}, {"ribs", "12"}, {"seed", "3"}}},
        {"nature.shell", {{"form", "starfish"}, {"size", "0.1"}, {"ribs", "5"}, {"seed", "5"}, {"shading", "smooth"}}},
        {"nature.shell", {{"form", "starfish"}, {"size", "0.6"}}},
        {"nature.shell", {{"form", "starfish"}, {"size", "0.6"}, {"ribs", "12"}, {"seed", "3"}}},
        {"nature.shell", {{"form", "starfish"}, {"size", "0.6"}, {"ribs", "5"}, {"seed", "5"}, {"shading", "smooth"}}},
        {"nature.shell", {{"form", "starfish"}, {"size", "1.0"}}},
        {"nature.shell", {{"form", "starfish"}, {"size", "1.0"}, {"ribs", "12"}, {"seed", "3"}}},
        {"nature.shell", {{"form", "starfish"}, {"size", "1.0"}, {"ribs", "5"}, {"seed", "5"}, {"shading", "smooth"}}},
        {"nature.shell", {{"form", "starfish"}, {"size", "2.0"}}},
        {"nature.shell", {{"form", "starfish"}, {"size", "2.0"}, {"ribs", "12"}, {"seed", "3"}}},
        {"nature.shell", {{"form", "starfish"}, {"size", "2.0"}, {"ribs", "5"}, {"seed", "5"}, {"shading", "smooth"}}},
        {"nature.shell", {{"form", "starfish"}, {"seed", "0"}}},
        {"nature.shell", {{"form", "starfish"}, {"seed", "2"}}},
        {"nature.shell", {{"form", "starfish"}, {"seed", "3"}, {"shading", "smooth"}}},
        {"nature.shell", {{"form", "starfish"}, {"seed", "5"}}},
        {"nature.shell", {{"form", "starfish"}, {"seed", "7"}}},
        {"nature.blocky_tree", {{"form", "cube"}, {"blocks", "1"}, {"shading", "smooth"}}},
        {"nature.blocky_tree", {{"form", "cube"}, {"blocks", "3"}}},
        {"nature.blocky_tree", {{"form", "cube"}, {"trunk_height", "0.3"}, {"canopy_size", "0.5"}}},
        {"nature.blocky_tree", {{"form", "cube"}, {"trunk_height", "0.3"}, {"canopy_size", "8.0"}, {"shading", "smooth"}}},
        {"nature.blocky_tree", {{"form", "cube"}, {"trunk_height", "0.6"}, {"canopy_size", "2.0"}}},
        {"nature.blocky_tree", {{"form", "cube"}, {"trunk_height", "8.0"}, {"canopy_size", "0.5"}}},
        {"nature.blocky_tree", {{"form", "cube"}, {"trunk_height", "8.0"}, {"canopy_size", "8.0"}, {"shading", "smooth"}}},
        {"nature.blocky_tree", {{"form", "cube"}, {"seed", "2"}}},
        {"nature.blocky_tree", {{"form", "tiers"}, {"blocks", "1"}}},
        {"nature.blocky_tree", {{"form", "tiers"}, {"blocks", "3"}, {"shading", "smooth"}}},
        {"nature.blocky_tree", {{"form", "tiers"}, {"trunk_height", "0.3"}, {"canopy_size", "0.5"}}},
        {"nature.blocky_tree", {{"form", "tiers"}, {"trunk_height", "0.3"}, {"canopy_size", "8.0"}}},
        {"nature.blocky_tree", {{"form", "tiers"}, {"trunk_height", "0.6"}, {"canopy_size", "2.0"}, {"shading", "smooth"}}},
        {"nature.blocky_tree", {{"form", "tiers"}, {"trunk_height", "8.0"}, {"canopy_size", "0.5"}}},
        {"nature.blocky_tree", {{"form", "tiers"}, {"trunk_height", "8.0"}, {"canopy_size", "8.0"}}},
        {"nature.blocky_tree", {{"form", "tiers"}, {"seed", "2"}, {"shading", "smooth"}}},
        {"nature.blocky_tree", {{"form", "cluster"}, {"blocks", "1"}}},
        {"nature.blocky_tree", {{"form", "cluster"}, {"blocks", "3"}}},
        {"nature.blocky_tree", {{"form", "cluster"}, {"trunk_height", "0.3"}, {"canopy_size", "0.5"}, {"shading", "smooth"}}},
        {"nature.blocky_tree", {{"form", "cluster"}, {"trunk_height", "0.3"}, {"canopy_size", "8.0"}}},
        {"nature.blocky_tree", {{"form", "cluster"}, {"trunk_height", "0.6"}, {"canopy_size", "2.0"}}},
        {"nature.blocky_tree", {{"form", "cluster"}, {"trunk_height", "8.0"}, {"canopy_size", "0.5"}, {"shading", "smooth"}}},
        {"nature.blocky_tree", {{"form", "cluster"}, {"trunk_height", "8.0"}, {"canopy_size", "8.0"}}},
        {"nature.blocky_tree", {{"form", "cluster"}, {"seed", "2"}}},
        {"architecture.stone_lantern", {{"cap", "square"}, {"height", "0.6"}, {"width", "0.3"}, {"shading", "smooth"}}},
        {"architecture.stone_lantern", {{"cap", "square"}, {"height", "0.6"}, {"width", "0.8"}}},
        {"architecture.stone_lantern", {{"cap", "square"}, {"height", "1.2"}, {"width", "0.6"}}},
        {"architecture.stone_lantern", {{"cap", "square"}, {"height", "1.2"}, {"width", "2.0"}, {"shading", "smooth"}}},
        {"architecture.stone_lantern", {{"cap", "square"}, {"height", "2.1"}, {"width", "0.6"}}},
        {"architecture.stone_lantern", {{"cap", "square"}, {"height", "2.1"}, {"width", "2.0"}}},
        {"architecture.stone_lantern", {{"cap", "square"}, {"height", "4.0"}, {"width", "0.6"}, {"shading", "smooth"}}},
        {"architecture.stone_lantern", {{"cap", "square"}, {"height", "4.0"}, {"width", "2.0"}}},
        {"architecture.stone_lantern", {{"cap", "square"}, {"cap_curve", "0.2"}}},
        {"architecture.stone_lantern", {{"cap", "square"}, {"cap_curve", "0.9"}, {"shading", "smooth"}}},
        {"architecture.stone_lantern", {{"cap", "square"}, {"cap_curve", "0.0"}, {"height", "4.0"}, {"width", "2.0"}}},
        {"architecture.stone_lantern", {{"cap", "square"}, {"height", "0.6"}, {"width", "2.0"}, {"cap_curve", "1.0"}}},
        {"architecture.stone_lantern", {{"cap", "hexagonal"}, {"height", "0.6"}, {"width", "0.3"}, {"shading", "smooth"}}},
        {"architecture.stone_lantern", {{"cap", "hexagonal"}, {"height", "0.6"}, {"width", "0.8"}}},
        {"architecture.stone_lantern", {{"cap", "hexagonal"}, {"height", "1.2"}, {"width", "0.3"}}},
        {"architecture.stone_lantern", {{"cap", "hexagonal"}, {"height", "1.2"}, {"width", "0.8"}, {"shading", "smooth"}}},
        {"architecture.stone_lantern", {{"cap", "hexagonal"}, {"height", "2.1"}, {"width", "0.3"}}},
        {"architecture.stone_lantern", {{"cap", "hexagonal"}, {"height", "2.1"}, {"width", "0.8"}}},
        {"architecture.stone_lantern", {{"cap", "hexagonal"}, {"height", "4.0"}, {"width", "0.3"}, {"shading", "smooth"}}},
        {"architecture.stone_lantern", {{"cap", "hexagonal"}, {"height", "4.0"}, {"width", "0.8"}}},
        {"architecture.stone_lantern", {{"cap", "hexagonal"}, {"cap_curve", "0.0"}}},
        {"architecture.stone_lantern", {{"cap", "hexagonal"}, {"cap_curve", "0.5"}, {"shading", "smooth"}}},
        {"architecture.stone_lantern", {{"cap", "hexagonal"}, {"cap_curve", "1.0"}}},
        {"architecture.stone_lantern", {{"cap", "hexagonal"}, {"cap_curve", "1.0"}, {"height", "4.0"}, {"width", "2.0"}}},
        {"architecture.stone_lantern", {{"cap", "hexagonal"}, {"height", "4.0"}, {"width", "0.3"}, {"cap_curve", "0.0"}, {"shading", "smooth"}}}
    };
    const auto apply = [](editor::Kit_parameter_values& values, const char* name, const char* text) -> bool {
        if (values.set_enum(name, text)) {
            return true;
        }
        const std::string_view view{text};
        if (view.find('.') == std::string_view::npos) {
            return values.set_int(name, std::stoi(std::string{view}));
        }
        return values.set_float(name, std::stof(std::string{view}));
    };
    for (const Form& form : forms) {
        editor::Kit_parameter_values values = defaults(get_shape(form.shape_id));
        std::string                  label  = form.shape_id;
        for (const std::pair<const char*, const char*>& value : form.values) {
            ASSERT_TRUE(apply(values, value.first, value.second)) << form.shape_id << " " << value.first;
            label += fmt::format(" {}={}", value.first, value.second);
        }
        expect_form_texcoords(label, values);
        const editor::Kit_mesh_report mesh_report = editor::check_kit_shape(values);
        EXPECT_TRUE(mesh_report.is_valid()) << label << ": " << (mesh_report.problems.empty() ? std::string{"none"} : mesh_report.problems.front());
    }
}

// The forms the defaults leave out of the rock and terrain shapes, over their derive ranges and seeds, faceted and smooth.
TEST(Kit_texcoords, c8_forms)
{
    class Form
    {
    public:
        const char*                                            shape_id;
        std::vector<std::pair<const char*, const char*>>       values;
    };
    const std::vector<Form> forms{
        {"nature.basalt_columns",  {{"shading", "smooth"}}},
        {"nature.cliff",           {{"shading", "smooth"}}},
        {"nature.shore",           {{"shading", "faceted"}}},
        {"nature.water",           {{"shading", "smooth"}}},
        {"nature.dune",            {{"shading", "faceted"}}},
        {"nature.ground_patch",    {{"shading", "faceted"}}},
        {"nature.boulder_cluster", {{"shading", "faceted"}}},
        {"nature.stepping_stone",  {{"shading", "faceted"}}},
        {"nature.rock_arch",       {{"shading", "smooth"}}},
        {"nature.rock_spire", {{"form", "pinnacle"}, {"shading", "faceted"}}},
        {"nature.rock_spire", {{"form", "pinnacle"}, {"shading", "smooth"}}},
        {"nature.rock_spire", {{"form", "pinnacle"}, {"roughness", "0.9"}, {"segments", "6"}, {"seed", "3"}, {"shading", "smooth"}}},
        {"nature.rock_spire", {{"form", "pinnacle"}, {"roughness", "0.9"}, {"segments", "20"}, {"seed", "7"}, {"shading", "smooth"}}},
        {"nature.rock_spire", {{"form", "pinnacle"}, {"roughness", "0.0"}, {"strata", "16"}, {"seed", "5"}, {"shading", "faceted"}}},
        {"nature.rock_spire", {{"form", "pinnacle"}, {"height", "0.5"}, {"radius", "0.2"}, {"seed", "11"}, {"shading", "smooth"}}},
        {"nature.rock_spire", {{"form", "pinnacle"}, {"height", "60.0"}, {"radius", "32.0"}, {"lean", "15.0"}, {"strata", "4"}, {"seed", "13"}, {"shading", "faceted"}}},
        {"nature.rock_spire", {{"form", "stack"}, {"shading", "faceted"}}},
        {"nature.rock_spire", {{"form", "stack"}, {"shading", "smooth"}}},
        {"nature.rock_spire", {{"form", "stack"}, {"roughness", "0.9"}, {"segments", "6"}, {"seed", "3"}, {"shading", "smooth"}}},
        {"nature.rock_spire", {{"form", "stack"}, {"roughness", "0.9"}, {"segments", "20"}, {"seed", "7"}, {"shading", "smooth"}}},
        {"nature.rock_spire", {{"form", "stack"}, {"roughness", "0.0"}, {"strata", "16"}, {"seed", "5"}, {"shading", "faceted"}}},
        {"nature.rock_spire", {{"form", "stack"}, {"height", "0.5"}, {"radius", "0.2"}, {"seed", "11"}, {"shading", "smooth"}}},
        {"nature.rock_spire", {{"form", "stack"}, {"height", "60.0"}, {"radius", "32.0"}, {"lean", "15.0"}, {"strata", "4"}, {"seed", "13"}, {"shading", "faceted"}}},
        {"nature.rock_spire", {{"form", "hoodoo"}, {"shading", "faceted"}}},
        {"nature.rock_spire", {{"form", "hoodoo"}, {"shading", "smooth"}}},
        {"nature.rock_spire", {{"form", "hoodoo"}, {"roughness", "0.9"}, {"segments", "6"}, {"seed", "3"}, {"shading", "smooth"}}},
        {"nature.rock_spire", {{"form", "hoodoo"}, {"roughness", "0.9"}, {"segments", "20"}, {"seed", "7"}, {"shading", "smooth"}}},
        {"nature.rock_spire", {{"form", "hoodoo"}, {"roughness", "0.0"}, {"strata", "16"}, {"seed", "5"}, {"shading", "faceted"}}},
        {"nature.rock_spire", {{"form", "hoodoo"}, {"height", "0.5"}, {"radius", "0.2"}, {"seed", "11"}, {"shading", "smooth"}}},
        {"nature.rock_spire", {{"form", "hoodoo"}, {"height", "60.0"}, {"radius", "32.0"}, {"lean", "15.0"}, {"strata", "4"}, {"seed", "13"}, {"shading", "faceted"}}},
        {"nature.rock_spire", {{"form", "mesa"}, {"shading", "faceted"}}},
        {"nature.rock_spire", {{"form", "mesa"}, {"shading", "smooth"}}},
        {"nature.rock_spire", {{"form", "mesa"}, {"roughness", "0.9"}, {"segments", "6"}, {"seed", "3"}, {"shading", "smooth"}}},
        {"nature.rock_spire", {{"form", "mesa"}, {"roughness", "0.9"}, {"segments", "20"}, {"seed", "7"}, {"shading", "smooth"}}},
        {"nature.rock_spire", {{"form", "mesa"}, {"roughness", "0.0"}, {"strata", "16"}, {"seed", "5"}, {"shading", "faceted"}}},
        {"nature.rock_spire", {{"form", "mesa"}, {"height", "0.5"}, {"radius", "0.2"}, {"seed", "11"}, {"shading", "smooth"}}},
        {"nature.rock_spire", {{"form", "mesa"}, {"height", "60.0"}, {"radius", "32.0"}, {"lean", "15.0"}, {"strata", "4"}, {"seed", "13"}, {"shading", "faceted"}}},
        {"nature.basalt_columns", {{"radius", "0.25"}}},
        {"nature.basalt_columns", {{"radius", "3.0"}, {"column_width", "0.4"}}},
        {"nature.basalt_columns", {{"radius", "8.0"}, {"column_width", "0.8"}, {"shading", "smooth"}}},
        {"nature.basalt_columns", {{"height", "0.5"}, {"height_spread", "0.6"}}},
        {"nature.basalt_columns", {{"height", "1.5"}, {"height_spread", "0.1"}, {"shading", "smooth"}}},
        {"nature.basalt_columns", {{"radius", "1.0"}, {"column_width", "0.8"}, {"height", "1.5"}, {"step", "0.05"}}},
        {"nature.basalt_columns", {{"seed", "3"}}},
        {"nature.basalt_columns", {{"seed", "7"}, {"shading", "smooth"}}},
        {"nature.cliff", {{"strata", "massive"}, {"ledges", "0"}, {"length", "2.0"}, {"height", "1.0"}}},
        {"nature.cliff", {{"strata", "massive"}, {"ledges", "3"}, {"length", "16.0"}, {"height", "4.0"}, {"shading", "smooth"}}},
        {"nature.cliff", {{"strata", "massive"}, {"overhang", "-0.2"}, {"roughness", "0.8"}, {"depth", "1.5"}, {"shading", "smooth"}}},
        {"nature.cliff", {{"strata", "massive"}, {"overhang", "0.05"}, {"roughness", "0.3"}, {"depth", "3.0"}}},
        {"nature.cliff", {{"strata", "massive"}, {"ledges", "2"}, {"seed", "3"}}},
        {"nature.cliff", {{"strata", "massive"}, {"seed", "7"}, {"shading", "smooth"}}},
        {"nature.cliff", {{"strata", "layered"}, {"ledges", "0"}, {"length", "2.0"}, {"height", "1.0"}}},
        {"nature.cliff", {{"strata", "layered"}, {"ledges", "3"}, {"length", "16.0"}, {"height", "4.0"}, {"shading", "smooth"}}},
        {"nature.cliff", {{"strata", "layered"}, {"overhang", "-0.2"}, {"roughness", "0.8"}, {"depth", "1.5"}, {"shading", "smooth"}}},
        {"nature.cliff", {{"strata", "layered"}, {"overhang", "0.05"}, {"roughness", "0.3"}, {"depth", "3.0"}}},
        {"nature.cliff", {{"strata", "layered"}, {"ledges", "2"}, {"seed", "3"}}},
        {"nature.cliff", {{"strata", "layered"}, {"seed", "7"}, {"shading", "smooth"}}},
        {"nature.cliff", {{"strata", "blocky"}, {"ledges", "0"}, {"length", "2.0"}, {"height", "1.0"}}},
        {"nature.cliff", {{"strata", "blocky"}, {"ledges", "3"}, {"length", "16.0"}, {"height", "4.0"}, {"shading", "smooth"}}},
        {"nature.cliff", {{"strata", "blocky"}, {"overhang", "-0.2"}, {"roughness", "0.8"}, {"depth", "1.5"}, {"shading", "smooth"}}},
        {"nature.cliff", {{"strata", "blocky"}, {"overhang", "0.05"}, {"roughness", "0.3"}, {"depth", "3.0"}}},
        {"nature.cliff", {{"strata", "blocky"}, {"ledges", "2"}, {"seed", "3"}}},
        {"nature.cliff", {{"strata", "blocky"}, {"seed", "7"}, {"shading", "smooth"}}},
        {"nature.cliff", {{"length", "64.0"}, {"height", "48.0"}, {"depth", "32.0"}}},
        {"nature.cliff", {{"length", "1.0"}, {"height", "0.5"}, {"depth", "1.5"}, {"shading", "smooth"}}},
        {"nature.shore", {{"length", "2.0"}, {"run", "5.0"}, {"undulation", "0.15"}, {"berm", "0.4"}}},
        {"nature.shore", {{"length", "8.0"}, {"run", "10.0"}, {"undulation", "0.0"}, {"berm", "0.0"}, {"shading", "faceted"}}},
        {"nature.shore", {{"length", "8.0"}, {"run", "5.0"}, {"undulation", "0.15"}, {"berm", "0.4"}, {"seed", "7"}}},
        {"nature.shore", {{"length", "2.0"}, {"run", "10.0"}, {"berm", "0.0"}, {"seed", "3"}, {"shading", "faceted"}}},
        {"nature.shore", {{"rise", "4.0"}, {"run", "10.0"}}},
        {"nature.shore", {{"rise", "0.1"}, {"berm", "0.8"}}},
        {"nature.shore", {{"length", "64.0"}, {"run", "64.0"}, {"undulation", "1.0"}}},
        {"nature.water", {{"width", "4.0"}, {"depth", "16.0"}, {"subdivisions", "31"}}},
        {"nature.water", {{"width", "16.0"}, {"depth", "4.0"}, {"subdivisions", "7"}, {"shading", "smooth"}}},
        {"nature.water", {{"width", "1.0"}, {"depth", "64.0"}, {"subdivisions", "2"}}},
        {"nature.dune", {{"segments", "8"}}},
        {"nature.dune", {{"segments", "48"}, {"shading", "faceted"}}},
        {"nature.dune", {{"asymmetry", "0.0"}, {"length", "9.0"}, {"width", "4.5"}}},
        {"nature.dune", {{"asymmetry", "0.4"}, {"length", "15.0"}, {"width", "7.0"}, {"height", "0.85"}}},
        {"nature.dune", {{"asymmetry", "0.8"}}},
        {"nature.dune", {{"seed", "3"}}},
        {"nature.dune", {{"seed", "7"}, {"segments", "9"}, {"shading", "faceted"}}},
        {"nature.dune", {{"length", "64.0"}, {"width", "32.0"}, {"height", "8.0"}}},
        {"nature.ground_patch", {{"size", "1.0"}, {"segments", "8"}}},
        {"nature.ground_patch", {{"size", "6.0"}, {"irregularity", "0.5"}, {"dome", "0.1"}, {"segments", "48"}}},
        {"nature.ground_patch", {{"irregularity", "0.1"}, {"dome", "0.0"}}},
        {"nature.ground_patch", {{"thickness", "0.4"}}},
        {"nature.ground_patch", {{"thickness", "0.01"}, {"seed", "3"}}},
        {"nature.ground_patch", {{"seed", "7"}, {"segments", "13"}, {"shading", "faceted"}}},
        {"nature.ground_patch", {{"size", "32.0"}, {"segments", "48"}, {"shading", "faceted"}}},
        {"nature.boulder_cluster", {{"form", "angular"}, {"count", "3"}, {"radius", "1.0"}, {"roughness", "0.3"}}},
        {"nature.boulder_cluster", {{"form", "angular"}, {"count", "9"}, {"radius", "4.0"}, {"roughness", "0.9"}, {"shading", "faceted"}}},
        {"nature.boulder_cluster", {{"form", "angular"}, {"size_spread", "0.8"}, {"seed", "3"}}},
        {"nature.boulder_cluster", {{"form", "angular"}, {"count", "2"}, {"roughness", "0.9"}, {"seed", "7"}}},
        {"nature.boulder_cluster", {{"form", "angular"}, {"count", "10"}, {"size_spread", "0.3"}, {"shading", "faceted"}}},
        {"nature.boulder_cluster", {{"form", "worn"}, {"count", "3"}, {"radius", "1.0"}, {"roughness", "0.3"}}},
        {"nature.boulder_cluster", {{"form", "worn"}, {"count", "9"}, {"radius", "4.0"}, {"roughness", "0.9"}, {"shading", "faceted"}}},
        {"nature.boulder_cluster", {{"form", "worn"}, {"size_spread", "0.8"}, {"seed", "3"}}},
        {"nature.boulder_cluster", {{"form", "worn"}, {"count", "2"}, {"roughness", "0.9"}, {"seed", "7"}}},
        {"nature.boulder_cluster", {{"form", "worn"}, {"count", "10"}, {"size_spread", "0.3"}, {"shading", "faceted"}}},
        {"nature.boulder_cluster", {{"form", "mixed"}, {"count", "3"}, {"radius", "1.0"}, {"roughness", "0.3"}}},
        {"nature.boulder_cluster", {{"form", "mixed"}, {"count", "9"}, {"radius", "4.0"}, {"roughness", "0.9"}, {"shading", "faceted"}}},
        {"nature.boulder_cluster", {{"form", "mixed"}, {"size_spread", "0.8"}, {"seed", "3"}}},
        {"nature.boulder_cluster", {{"form", "mixed"}, {"count", "2"}, {"roughness", "0.9"}, {"seed", "7"}}},
        {"nature.boulder_cluster", {{"form", "mixed"}, {"count", "10"}, {"size_spread", "0.3"}, {"shading", "faceted"}}},
        {"nature.boulder_cluster", {{"radius", "0.3"}, {"count", "5"}}},
        {"nature.boulder_cluster", {{"radius", "16.0"}, {"count", "10"}, {"roughness", "1.0"}}},
        {"nature.stepping_stone", {{"sides", "5"}, {"diameter", "0.6"}, {"thickness", "0.2"}}},
        {"nature.stepping_stone", {{"sides", "5"}, {"diameter", "1.5"}, {"thickness", "0.4"}, {"shading", "faceted"}}},
        {"nature.stepping_stone", {{"sides", "7"}, {"diameter", "1.5"}, {"thickness", "0.2"}, {"seed", "3"}}},
        {"nature.stepping_stone", {{"sides", "7"}, {"diameter", "0.6"}, {"thickness", "0.4"}, {"seed", "7"}, {"shading", "faceted"}}},
        {"nature.stepping_stone", {{"sides", "9"}, {"diameter", "0.6"}, {"thickness", "0.2"}}},
        {"nature.stepping_stone", {{"sides", "9"}, {"diameter", "1.5"}, {"thickness", "0.4"}, {"shading", "faceted"}}},
        {"nature.stepping_stone", {{"diameter", "0.3"}, {"thickness", "0.5"}}},
        {"nature.rock_arch", {{"span", "2.5"}, {"rise", "2.6"}, {"thickness", "0.8"}, {"depth", "1.2"}, {"roughness", "0.3"}}},
        {"nature.rock_arch", {{"span", "5.0"}, {"rise", "4.0"}, {"thickness", "2.0"}, {"depth", "2.6"}, {"roughness", "0.9"}, {"segments", "8"}}},
        {"nature.rock_arch", {{"span", "2.5"}, {"rise", "4.0"}, {"thickness", "0.8"}, {"depth", "2.6"}, {"roughness", "0.6"}, {"shading", "smooth"}}},
        {"nature.rock_arch", {{"segments", "8"}, {"shading", "smooth"}}},
        {"nature.rock_arch", {{"segments", "24"}, {"roughness", "0.3"}, {"shading", "smooth"}}},
        {"nature.rock_arch", {{"segments", "24"}, {"roughness", "0.9"}}},
        {"nature.rock_arch", {{"span", "12.0"}, {"rise", "10.0"}}},
        {"nature.rock_arch", {{"span", "1.0"}, {"rise", "1.0"}, {"thickness", "0.4"}, {"depth", "0.5"}}},
        {"nature.rock_arch", {{"seed", "3"}}},
        {"nature.rock_arch", {{"seed", "7"}, {"shading", "smooth"}}},
        {"nature.rock_arch", {{"roughness", "0.9"}, {"seed", "5"}}}
    };
    const auto apply = [](editor::Kit_parameter_values& values, const char* name, const char* text) -> bool {
        if (values.set_enum(name, text)) {
            return true;
        }
        const std::string_view view{text};
        if (view.find('.') == std::string_view::npos) {
            return values.set_int(name, std::stoi(std::string{view}));
        }
        return values.set_float(name, std::stof(std::string{view}));
    };
    for (const Form& form : forms) {
        editor::Kit_parameter_values values = defaults(get_shape(form.shape_id));
        std::string                  label  = form.shape_id;
        for (const std::pair<const char*, const char*>& value : form.values) {
            ASSERT_TRUE(apply(values, value.first, value.second)) << form.shape_id << " " << value.first;
            label += fmt::format(" {}={}", value.first, value.second);
        }
        expect_form_texcoords(label, values);
        const editor::Kit_mesh_report mesh_report = editor::check_kit_shape(values);
        EXPECT_TRUE(mesh_report.is_valid()) << label << ": " << (mesh_report.problems.empty() ? std::string{"none"} : mesh_report.problems.front());
    }
}

// The plant shapes and the other shapes of kit_shapes_nature.cpp: each default in the other shading, the derive range
// ends, species and forms, seeds; faceted and smooth (doc/plans/level_kit_texcoords.md C9 lists the forms left out).
TEST(Kit_texcoords, c9_forms)
{
    class Form
    {
    public:
        const char*                                      shape_id;
        std::vector<std::pair<const char*, const char*>> values;
    };
    const std::vector<Form> forms{
        {"nature.rock", {{"shading", "smooth"}}},
        {"nature.rock", {{"form", "boulder"}, {"size", "0.6"}, {"roughness", "0.25"}, {"pieces", "1"}, {"seed", "0"}, {"shading", "faceted"}}},
        {"nature.rock", {{"form", "boulder"}, {"size", "1.5"}, {"roughness", "0.25"}, {"pieces", "1"}, {"seed", "0"}, {"shading", "faceted"}}},
        {"nature.rock", {{"form", "angular"}, {"size", "0.6"}, {"roughness", "0.25"}, {"pieces", "1"}, {"seed", "0"}, {"shading", "faceted"}}},
        {"nature.rock", {{"form", "angular"}, {"size", "1.5"}, {"roughness", "0.25"}, {"pieces", "1"}, {"seed", "0"}, {"shading", "faceted"}}},
        {"nature.rock", {{"form", "slab"}, {"size", "0.6"}, {"roughness", "0.25"}, {"pieces", "1"}, {"seed", "0"}, {"shading", "faceted"}}},
        {"nature.rock", {{"form", "slab"}, {"size", "1.5"}, {"roughness", "0.25"}, {"pieces", "1"}, {"seed", "0"}, {"shading", "faceted"}}},
        {"nature.rock", {{"form", "layered"}, {"size", "0.6"}, {"roughness", "0.25"}, {"pieces", "1"}, {"seed", "0"}, {"shading", "faceted"}}},
        {"nature.rock", {{"form", "layered"}, {"size", "1.5"}, {"roughness", "0.25"}, {"pieces", "1"}, {"seed", "0"}, {"shading", "faceted"}}},
        {"nature.rock", {{"form", "boulder"}, {"size", "0.6"}, {"roughness", "0.25"}, {"pieces", "1"}, {"seed", "0"}, {"shading", "smooth"}}},
        {"nature.rock", {{"form", "boulder"}, {"size", "1.5"}, {"roughness", "0.25"}, {"pieces", "1"}, {"seed", "0"}, {"shading", "smooth"}}},
        {"nature.rock", {{"form", "angular"}, {"size", "0.6"}, {"roughness", "0.25"}, {"pieces", "1"}, {"seed", "0"}, {"shading", "smooth"}}},
        {"nature.rock", {{"form", "angular"}, {"size", "1.5"}, {"roughness", "0.25"}, {"pieces", "1"}, {"seed", "0"}, {"shading", "smooth"}}},
        {"nature.rock", {{"form", "slab"}, {"size", "0.6"}, {"roughness", "0.25"}, {"pieces", "1"}, {"seed", "0"}, {"shading", "smooth"}}},
        {"nature.rock", {{"form", "slab"}, {"size", "1.5"}, {"roughness", "0.25"}, {"pieces", "1"}, {"seed", "0"}, {"shading", "smooth"}}},
        {"nature.rock", {{"form", "layered"}, {"size", "0.6"}, {"roughness", "0.25"}, {"pieces", "1"}, {"seed", "0"}, {"shading", "smooth"}}},
        {"nature.rock", {{"form", "layered"}, {"size", "1.5"}, {"roughness", "0.25"}, {"pieces", "1"}, {"seed", "0"}, {"shading", "smooth"}}},
        {"nature.hill", {{"shading", "faceted"}}},
        {"nature.hill", {{"radius", "2.5"}, {"height", "0.5"}, {"rocks", "1"}, {"seed", "0"}, {"shading", "faceted"}}},
        {"nature.hill", {{"radius", "2.5"}, {"height", "0.5"}, {"rocks", "3"}, {"seed", "0"}, {"shading", "faceted"}}},
        {"nature.hill", {{"radius", "2.5"}, {"height", "0.9"}, {"rocks", "1"}, {"seed", "3"}, {"shading", "faceted"}}},
        {"nature.hill", {{"radius", "2.5"}, {"height", "0.9"}, {"rocks", "3"}, {"seed", "7"}, {"shading", "faceted"}}},
        {"nature.hill", {{"radius", "6.0"}, {"height", "0.5"}, {"rocks", "1"}, {"seed", "7"}, {"shading", "faceted"}}},
        {"nature.hill", {{"radius", "6.0"}, {"height", "0.9"}, {"rocks", "1"}, {"seed", "0"}, {"shading", "faceted"}}},
        {"nature.hill", {{"radius", "6.0"}, {"height", "0.9"}, {"rocks", "3"}, {"seed", "3"}, {"shading", "faceted"}}},
        {"nature.hill", {{"radius", "2.5"}, {"height", "0.5"}, {"rocks", "1"}, {"seed", "0"}, {"shading", "smooth"}}},
        {"nature.hill", {{"radius", "2.5"}, {"height", "0.5"}, {"rocks", "3"}, {"seed", "0"}, {"shading", "smooth"}}},
        {"nature.hill", {{"radius", "2.5"}, {"height", "0.9"}, {"rocks", "1"}, {"seed", "3"}, {"shading", "smooth"}}},
        {"nature.hill", {{"radius", "2.5"}, {"height", "0.9"}, {"rocks", "3"}, {"seed", "7"}, {"shading", "smooth"}}},
        {"nature.hill", {{"radius", "6.0"}, {"height", "0.5"}, {"rocks", "1"}, {"seed", "7"}, {"shading", "smooth"}}},
        {"nature.hill", {{"radius", "6.0"}, {"height", "0.9"}, {"rocks", "1"}, {"seed", "0"}, {"shading", "smooth"}}},
        {"nature.hill", {{"radius", "6.0"}, {"height", "0.9"}, {"rocks", "3"}, {"seed", "3"}, {"shading", "smooth"}}},
        {"nature.hill", {{"segments", "8"}, {"shading", "faceted"}}},
        {"nature.hill", {{"segments", "40"}, {"shading", "faceted"}}},
        {"nature.hill", {{"segments", "8"}, {"shading", "smooth"}}},
        {"nature.hill", {{"segments", "40"}, {"shading", "smooth"}}},
        {"nature.land_mass", {{"footprint", "3.0"}, {"height", "0.5"}, {"erosion", "0.2"}, {"seed", "3"}, {"shading", "faceted"}}},
        {"nature.land_mass", {{"footprint", "3.0"}, {"height", "0.5"}, {"erosion", "0.9"}, {"seed", "3"}, {"shading", "faceted"}}},
        {"nature.land_mass", {{"footprint", "3.0"}, {"height", "2.0"}, {"erosion", "0.2"}, {"seed", "3"}, {"shading", "faceted"}}},
        {"nature.land_mass", {{"footprint", "3.0"}, {"height", "2.0"}, {"erosion", "0.9"}, {"seed", "3"}, {"shading", "faceted"}}},
        {"nature.land_mass", {{"footprint", "8.0"}, {"height", "0.5"}, {"erosion", "0.2"}, {"seed", "3"}, {"shading", "faceted"}}},
        {"nature.land_mass", {{"footprint", "8.0"}, {"height", "0.5"}, {"erosion", "0.9"}, {"seed", "3"}, {"shading", "faceted"}}},
        {"nature.land_mass", {{"footprint", "8.0"}, {"height", "2.0"}, {"erosion", "0.2"}, {"seed", "3"}, {"shading", "faceted"}}},
        {"nature.land_mass", {{"footprint", "8.0"}, {"height", "2.0"}, {"erosion", "0.9"}, {"seed", "3"}, {"shading", "faceted"}}},
        {"nature.land_mass", {{"footprint", "3.0"}, {"height", "0.5"}, {"erosion", "0.2"}, {"seed", "3"}, {"shading", "smooth"}}},
        {"nature.land_mass", {{"footprint", "3.0"}, {"height", "0.5"}, {"erosion", "0.9"}, {"seed", "3"}, {"shading", "smooth"}}},
        {"nature.land_mass", {{"footprint", "3.0"}, {"height", "2.0"}, {"erosion", "0.2"}, {"seed", "3"}, {"shading", "smooth"}}},
        {"nature.land_mass", {{"footprint", "3.0"}, {"height", "2.0"}, {"erosion", "0.9"}, {"seed", "3"}, {"shading", "smooth"}}},
        {"nature.land_mass", {{"footprint", "8.0"}, {"height", "0.5"}, {"erosion", "0.2"}, {"seed", "3"}, {"shading", "smooth"}}},
        {"nature.land_mass", {{"footprint", "8.0"}, {"height", "0.5"}, {"erosion", "0.9"}, {"seed", "3"}, {"shading", "smooth"}}},
        {"nature.land_mass", {{"footprint", "8.0"}, {"height", "2.0"}, {"erosion", "0.2"}, {"seed", "3"}, {"shading", "smooth"}}},
        {"nature.land_mass", {{"footprint", "8.0"}, {"height", "2.0"}, {"erosion", "0.9"}, {"seed", "3"}, {"shading", "smooth"}}},
        {"nature.land_mass", {{"segments", "8"}, {"shading", "faceted"}}},
        {"nature.land_mass", {{"segments", "8"}, {"shading", "smooth"}}},
        {"nature.land_mass", {{"segments", "48"}, {"shading", "faceted"}}},
        {"nature.land_mass", {{"segments", "48"}, {"shading", "smooth"}}},
        {"nature.land_mass", {{"footprint", "0.5"}, {"height", "0.05"}, {"seed", "7"}, {"shading", "faceted"}}},
        {"nature.land_mass", {{"footprint", "0.5"}, {"height", "0.05"}, {"seed", "7"}, {"shading", "smooth"}}},
        {"nature.tree", {{"shading", "faceted"}}},
        {"nature.tree", {{"species", "broadleaf"}, {"trunk_height", "0.4"}, {"canopy_size", "1.5"}, {"seed", "0"}, {"shading", "faceted"}}},
        {"nature.tree", {{"species", "broadleaf"}, {"trunk_height", "0.4"}, {"canopy_size", "3.0"}, {"seed", "0"}, {"shading", "faceted"}}},
        {"nature.tree", {{"species", "broadleaf"}, {"trunk_height", "0.8"}, {"canopy_size", "1.5"}, {"seed", "0"}, {"shading", "faceted"}}},
        {"nature.tree", {{"species", "broadleaf"}, {"trunk_height", "0.8"}, {"canopy_size", "3.0"}, {"seed", "0"}, {"shading", "faceted"}}},
        {"nature.tree", {{"species", "conifer"}, {"trunk_height", "0.4"}, {"canopy_size", "1.5"}, {"seed", "3"}, {"shading", "faceted"}}},
        {"nature.tree", {{"species", "conifer"}, {"trunk_height", "0.4"}, {"canopy_size", "3.0"}, {"seed", "3"}, {"shading", "faceted"}}},
        {"nature.tree", {{"species", "conifer"}, {"trunk_height", "0.8"}, {"canopy_size", "1.5"}, {"seed", "3"}, {"shading", "faceted"}}},
        {"nature.tree", {{"species", "conifer"}, {"trunk_height", "0.8"}, {"canopy_size", "3.0"}, {"seed", "3"}, {"shading", "faceted"}}},
        {"nature.tree", {{"species", "bare"}, {"trunk_height", "0.4"}, {"canopy_size", "1.5"}, {"seed", "7"}, {"shading", "faceted"}}},
        {"nature.tree", {{"species", "bare"}, {"trunk_height", "0.4"}, {"canopy_size", "3.0"}, {"seed", "7"}, {"shading", "faceted"}}},
        {"nature.tree", {{"species", "bare"}, {"trunk_height", "0.8"}, {"canopy_size", "1.5"}, {"seed", "7"}, {"shading", "faceted"}}},
        {"nature.tree", {{"species", "broadleaf"}, {"trunk_height", "0.4"}, {"canopy_size", "1.5"}, {"seed", "3"}, {"shading", "smooth"}}},
        {"nature.tree", {{"species", "conifer"}, {"trunk_height", "0.4"}, {"canopy_size", "1.5"}, {"seed", "0"}, {"shading", "smooth"}}},
        {"nature.tree", {{"species", "conifer"}, {"trunk_height", "0.4"}, {"canopy_size", "3.0"}, {"seed", "0"}, {"shading", "smooth"}}},
        {"nature.tree", {{"species", "conifer"}, {"trunk_height", "0.8"}, {"canopy_size", "1.5"}, {"seed", "0"}, {"shading", "smooth"}}},
        {"nature.tree", {{"species", "conifer"}, {"trunk_height", "0.8"}, {"canopy_size", "3.0"}, {"seed", "3"}, {"shading", "smooth"}}},
        {"nature.tree", {{"species", "bare"}, {"trunk_height", "0.4"}, {"canopy_size", "1.5"}, {"seed", "3"}, {"shading", "smooth"}}},
        {"nature.tree", {{"species", "bare"}, {"trunk_height", "0.8"}, {"canopy_size", "1.5"}, {"seed", "3"}, {"shading", "smooth"}}},
        {"nature.bush", {{"shading", "faceted"}}},
        {"nature.bush", {{"size", "0.6"}, {"twigs", "2"}, {"seed", "0"}, {"shading", "faceted"}}},
        {"nature.bush", {{"size", "0.6"}, {"twigs", "2"}, {"seed", "3"}, {"shading", "faceted"}}},
        {"nature.bush", {{"size", "0.6"}, {"twigs", "4"}, {"seed", "0"}, {"shading", "faceted"}}},
        {"nature.bush", {{"size", "0.6"}, {"twigs", "4"}, {"seed", "3"}, {"shading", "faceted"}}},
        {"nature.bush", {{"size", "1.4"}, {"twigs", "2"}, {"seed", "0"}, {"shading", "faceted"}}},
        {"nature.bush", {{"size", "1.4"}, {"twigs", "2"}, {"seed", "3"}, {"shading", "faceted"}}},
        {"nature.bush", {{"size", "1.4"}, {"twigs", "4"}, {"seed", "0"}, {"shading", "faceted"}}},
        {"nature.bush", {{"size", "1.4"}, {"twigs", "4"}, {"seed", "3"}, {"shading", "faceted"}}},
        {"nature.bush", {{"size", "0.6"}, {"twigs", "2"}, {"seed", "0"}, {"shading", "smooth"}}},
        {"nature.bush", {{"size", "0.6"}, {"twigs", "4"}, {"seed", "0"}, {"shading", "smooth"}}},
        {"nature.bush", {{"size", "1.4"}, {"twigs", "2"}, {"seed", "7"}, {"shading", "smooth"}}},
        {"nature.bush", {{"size", "1.4"}, {"twigs", "4"}, {"seed", "0"}, {"shading", "smooth"}}},
        {"nature.bush", {{"seed", "3"}, {"shading", "smooth"}}},
        {"nature.bush", {{"seed", "17"}, {"shading", "smooth"}}},
        {"nature.bush", {{"detail", "0.1"}, {"shading", "smooth"}}},
        {"nature.tree", {{"detail", "0.1"}, {"shading", "smooth"}}},
        {"nature.tree", {{"species", "broadleaf"}, {"seed", "3"}, {"shading", "faceted"}}},
        {"nature.tree", {{"species", "broadleaf"}, {"seed", "3"}, {"shading", "smooth"}}},
        {"nature.tree", {{"species", "bare"}, {"seed", "3"}, {"shading", "faceted"}}},
        {"nature.tree", {{"species", "bare"}, {"seed", "3"}, {"shading", "smooth"}}},
        {"nature.tree", {{"species", "broadleaf"}, {"trunk_height", "0.8"}, {"canopy_size", "3.0"}, {"seed", "17"}, {"shading", "smooth"}}},
        {"nature.tree", {{"species", "conifer"}, {"trunk_height", "0.8"}, {"canopy_size", "3.0"}, {"seed", "17"}, {"shading", "smooth"}}},
        {"nature.palm", {{"shading", "faceted"}}},
        {"nature.palm", {{"species", "coconut"}, {"height", "1.0"}, {"bend", "0.0"}, {"fronds", "8"}, {"frond_length", "3.0"}, {"droop", "0.2"}, {"seed", "0"}, {"shading", "faceted"}}},
        {"nature.palm", {{"species", "coconut"}, {"height", "5.0"}, {"bend", "0.0"}, {"fronds", "8"}, {"frond_length", "3.0"}, {"droop", "0.2"}, {"seed", "0"}, {"shading", "faceted"}}},
        {"nature.palm", {{"species", "date"}, {"height", "1.0"}, {"bend", "0.35"}, {"fronds", "20"}, {"frond_length", "3.0"}, {"droop", "0.7"}, {"seed", "3"}, {"shading", "faceted"}}},
        {"nature.palm", {{"species", "date"}, {"height", "5.0"}, {"bend", "0.35"}, {"fronds", "20"}, {"frond_length", "3.0"}, {"droop", "0.7"}, {"seed", "3"}, {"shading", "faceted"}}},
        {"nature.palm", {{"species", "royal"}, {"height", "1.0"}, {"bend", "0.35"}, {"fronds", "8"}, {"frond_length", "5.5"}, {"droop", "0.7"}, {"seed", "7"}, {"shading", "faceted"}}},
        {"nature.palm", {{"species", "royal"}, {"height", "5.0"}, {"bend", "0.35"}, {"fronds", "8"}, {"frond_length", "5.5"}, {"droop", "0.7"}, {"seed", "7"}, {"shading", "faceted"}}},
        {"nature.palm", {{"species", "fan"}, {"height", "5.0"}, {"bend", "0.0"}, {"fronds", "8"}, {"frond_length", "3.0"}, {"droop", "0.2"}, {"seed", "0"}, {"shading", "faceted"}}},
        {"nature.palm", {{"species", "bottle"}, {"height", "1.0"}, {"bend", "0.0"}, {"fronds", "8"}, {"frond_length", "3.0"}, {"droop", "0.2"}, {"seed", "0"}, {"shading", "faceted"}}},
        {"nature.palm", {{"species", "bottle"}, {"height", "5.0"}, {"bend", "0.35"}, {"fronds", "20"}, {"frond_length", "3.0"}, {"droop", "0.7"}, {"seed", "3"}, {"shading", "faceted"}}},
        {"nature.palm", {{"species", "coconut"}, {"height", "1.0"}, {"bend", "0.0"}, {"fronds", "8"}, {"frond_length", "3.0"}, {"droop", "0.2"}, {"seed", "0"}, {"shading", "smooth"}}},
        {"nature.palm", {{"species", "coconut"}, {"height", "5.0"}, {"bend", "0.0"}, {"fronds", "8"}, {"frond_length", "3.0"}, {"droop", "0.2"}, {"seed", "0"}, {"shading", "smooth"}}},
        {"nature.palm", {{"species", "date"}, {"height", "1.0"}, {"bend", "0.35"}, {"fronds", "20"}, {"frond_length", "3.0"}, {"droop", "0.7"}, {"seed", "3"}, {"shading", "smooth"}}},
        {"nature.palm", {{"species", "date"}, {"height", "5.0"}, {"bend", "0.35"}, {"fronds", "20"}, {"frond_length", "3.0"}, {"droop", "0.7"}, {"seed", "3"}, {"shading", "smooth"}}},
        {"nature.palm", {{"species", "royal"}, {"height", "1.0"}, {"bend", "0.35"}, {"fronds", "8"}, {"frond_length", "5.5"}, {"droop", "0.7"}, {"seed", "7"}, {"shading", "smooth"}}},
        {"nature.palm", {{"species", "royal"}, {"height", "5.0"}, {"bend", "0.35"}, {"fronds", "8"}, {"frond_length", "5.5"}, {"droop", "0.7"}, {"seed", "7"}, {"shading", "smooth"}}},
        {"nature.palm", {{"species", "fan"}, {"height", "5.0"}, {"bend", "0.0"}, {"fronds", "8"}, {"frond_length", "3.0"}, {"droop", "0.2"}, {"seed", "0"}, {"shading", "smooth"}}},
        {"nature.palm", {{"species", "bottle"}, {"height", "1.0"}, {"bend", "0.0"}, {"fronds", "8"}, {"frond_length", "3.0"}, {"droop", "0.2"}, {"seed", "0"}, {"shading", "smooth"}}},
        {"nature.palm", {{"species", "bottle"}, {"height", "5.0"}, {"bend", "0.35"}, {"fronds", "20"}, {"frond_length", "3.0"}, {"droop", "0.7"}, {"seed", "3"}, {"shading", "smooth"}}},
        {"nature.palm", {{"segments", "4"}, {"shading", "faceted"}}},
        {"nature.palm", {{"segments", "12"}, {"shading", "faceted"}}},
        {"nature.palm", {{"segments", "4"}, {"shading", "smooth"}}},
        {"nature.palm", {{"segments", "12"}, {"shading", "smooth"}}},
        {"nature.palm_clump", {{"shading", "faceted"}}},
        {"nature.palm_clump", {{"species", "areca"}, {"stems", "3"}, {"height", "0.6"}, {"spread", "0.2"}, {"fronds", "4"}, {"seed", "0"}, {"shading", "faceted"}}},
        {"nature.palm_clump", {{"species", "areca"}, {"stems", "3"}, {"height", "1.6"}, {"spread", "0.8"}, {"fronds", "4"}, {"seed", "3"}, {"shading", "faceted"}}},
        {"nature.palm_clump", {{"species", "areca"}, {"stems", "9"}, {"height", "1.6"}, {"spread", "0.2"}, {"fronds", "4"}, {"seed", "0"}, {"shading", "faceted"}}},
        {"nature.palm_clump", {{"species", "rhapis"}, {"stems", "3"}, {"height", "0.6"}, {"spread", "0.8"}, {"fronds", "4"}, {"seed", "3"}, {"shading", "faceted"}}},
        {"nature.palm_clump", {{"species", "rhapis"}, {"stems", "9"}, {"height", "0.6"}, {"spread", "0.2"}, {"fronds", "4"}, {"seed", "0"}, {"shading", "faceted"}}},
        {"nature.palm_clump", {{"species", "rhapis"}, {"stems", "9"}, {"height", "1.6"}, {"spread", "0.8"}, {"fronds", "4"}, {"seed", "3"}, {"shading", "faceted"}}},
        {"nature.palm_clump", {{"species", "nipa"}, {"stems", "3"}, {"height", "1.6"}, {"spread", "0.2"}, {"fronds", "4"}, {"seed", "0"}, {"shading", "faceted"}}},
        {"nature.palm_clump", {{"species", "nipa"}, {"stems", "9"}, {"height", "0.6"}, {"spread", "0.8"}, {"fronds", "4"}, {"seed", "3"}, {"shading", "faceted"}}},
        {"nature.palm_clump", {{"species", "areca"}, {"stems", "3"}, {"height", "0.6"}, {"spread", "0.2"}, {"fronds", "4"}, {"seed", "0"}, {"shading", "smooth"}}},
        {"nature.palm_clump", {{"species", "areca"}, {"stems", "3"}, {"height", "1.6"}, {"spread", "0.8"}, {"fronds", "4"}, {"seed", "3"}, {"shading", "smooth"}}},
        {"nature.palm_clump", {{"species", "areca"}, {"stems", "9"}, {"height", "1.6"}, {"spread", "0.2"}, {"fronds", "4"}, {"seed", "0"}, {"shading", "smooth"}}},
        {"nature.palm_clump", {{"species", "rhapis"}, {"stems", "3"}, {"height", "0.6"}, {"spread", "0.8"}, {"fronds", "4"}, {"seed", "3"}, {"shading", "smooth"}}},
        {"nature.palm_clump", {{"species", "rhapis"}, {"stems", "9"}, {"height", "0.6"}, {"spread", "0.2"}, {"fronds", "4"}, {"seed", "0"}, {"shading", "smooth"}}},
        {"nature.palm_clump", {{"species", "rhapis"}, {"stems", "9"}, {"height", "1.6"}, {"spread", "0.8"}, {"fronds", "4"}, {"seed", "3"}, {"shading", "smooth"}}},
        {"nature.palm_clump", {{"species", "nipa"}, {"stems", "3"}, {"height", "1.6"}, {"spread", "0.2"}, {"fronds", "4"}, {"seed", "0"}, {"shading", "smooth"}}},
        {"nature.palm_clump", {{"species", "nipa"}, {"stems", "9"}, {"height", "0.6"}, {"spread", "0.8"}, {"fronds", "4"}, {"seed", "3"}, {"shading", "smooth"}}},
        {"nature.palm_shrub", {{"shading", "faceted"}}},
        {"nature.palm_shrub", {{"species", "palmetto"}, {"size", "0.6"}, {"fronds", "5"}, {"seed", "0"}, {"shading", "faceted"}}},
        {"nature.palm_shrub", {{"species", "palmetto"}, {"size", "0.6"}, {"fronds", "16"}, {"seed", "3"}, {"shading", "faceted"}}},
        {"nature.palm_shrub", {{"species", "palmetto"}, {"size", "2.5"}, {"fronds", "16"}, {"seed", "0"}, {"shading", "faceted"}}},
        {"nature.palm_shrub", {{"species", "cycad"}, {"size", "0.6"}, {"fronds", "5"}, {"seed", "3"}, {"shading", "faceted"}}},
        {"nature.palm_shrub", {{"species", "cycad"}, {"size", "2.5"}, {"fronds", "5"}, {"seed", "0"}, {"shading", "faceted"}}},
        {"nature.palm_shrub", {{"species", "cycad"}, {"size", "2.5"}, {"fronds", "16"}, {"seed", "3"}, {"shading", "faceted"}}},
        {"nature.palm_shrub", {{"species", "seedling"}, {"size", "0.6"}, {"fronds", "16"}, {"seed", "0"}, {"shading", "faceted"}}},
        {"nature.palm_shrub", {{"species", "seedling"}, {"size", "2.5"}, {"fronds", "5"}, {"seed", "3"}, {"shading", "faceted"}}},
        {"nature.palm_shrub", {{"species", "palmetto"}, {"size", "0.6"}, {"fronds", "5"}, {"seed", "0"}, {"shading", "smooth"}}},
        {"nature.palm_shrub", {{"species", "palmetto"}, {"size", "0.6"}, {"fronds", "16"}, {"seed", "3"}, {"shading", "smooth"}}},
        {"nature.palm_shrub", {{"species", "palmetto"}, {"size", "2.5"}, {"fronds", "16"}, {"seed", "0"}, {"shading", "smooth"}}},
        {"nature.palm_shrub", {{"species", "cycad"}, {"size", "0.6"}, {"fronds", "5"}, {"seed", "3"}, {"shading", "smooth"}}},
        {"nature.palm_shrub", {{"species", "cycad"}, {"size", "2.5"}, {"fronds", "5"}, {"seed", "0"}, {"shading", "smooth"}}},
        {"nature.palm_shrub", {{"species", "cycad"}, {"size", "2.5"}, {"fronds", "16"}, {"seed", "3"}, {"shading", "smooth"}}},
        {"nature.palm_shrub", {{"species", "seedling"}, {"size", "0.6"}, {"fronds", "16"}, {"seed", "0"}, {"shading", "smooth"}}},
        {"nature.palm_shrub", {{"species", "seedling"}, {"size", "2.5"}, {"fronds", "5"}, {"seed", "3"}, {"shading", "smooth"}}},
        {"nature.leaf_plant", {{"shading", "faceted"}}},
        {"nature.leaf_plant", {{"form", "banana"}, {"height", "0.4"}, {"leaves", "4"}, {"droop", "0.1"}, {"leaf_width", "0.25"}, {"seed", "0"}, {"shading", "faceted"}}},
        {"nature.leaf_plant", {{"form", "banana"}, {"height", "0.4"}, {"leaves", "12"}, {"droop", "0.7"}, {"leaf_width", "0.25"}, {"seed", "3"}, {"shading", "faceted"}}},
        {"nature.leaf_plant", {{"form", "banana"}, {"height", "4.0"}, {"leaves", "12"}, {"droop", "0.1"}, {"leaf_width", "0.25"}, {"seed", "0"}, {"shading", "faceted"}}},
        {"nature.leaf_plant", {{"form", "taro"}, {"height", "0.4"}, {"leaves", "4"}, {"droop", "0.7"}, {"leaf_width", "0.25"}, {"seed", "3"}, {"shading", "faceted"}}},
        {"nature.leaf_plant", {{"form", "taro"}, {"height", "4.0"}, {"leaves", "4"}, {"droop", "0.1"}, {"leaf_width", "0.25"}, {"seed", "0"}, {"shading", "faceted"}}},
        {"nature.leaf_plant", {{"form", "taro"}, {"height", "4.0"}, {"leaves", "12"}, {"droop", "0.1"}, {"leaf_width", "0.45"}, {"seed", "7"}, {"shading", "faceted"}}},
        {"nature.leaf_plant", {{"form", "strelitzia"}, {"height", "0.4"}, {"leaves", "12"}, {"droop", "0.1"}, {"leaf_width", "0.25"}, {"seed", "0"}, {"shading", "faceted"}}},
        {"nature.leaf_plant", {{"form", "strelitzia"}, {"height", "4.0"}, {"leaves", "4"}, {"droop", "0.1"}, {"leaf_width", "0.45"}, {"seed", "7"}, {"shading", "faceted"}}},
        {"nature.leaf_plant", {{"form", "fern"}, {"height", "0.4"}, {"leaves", "4"}, {"droop", "0.7"}, {"leaf_width", "0.25"}, {"seed", "3"}, {"shading", "faceted"}}},
        {"nature.leaf_plant", {{"form", "fern"}, {"height", "0.4"}, {"leaves", "12"}, {"droop", "0.1"}, {"leaf_width", "0.45"}, {"seed", "7"}, {"shading", "faceted"}}},
        {"nature.leaf_plant", {{"form", "fern"}, {"height", "4.0"}, {"leaves", "12"}, {"droop", "0.7"}, {"leaf_width", "0.25"}, {"seed", "3"}, {"shading", "faceted"}}},
        {"nature.leaf_plant", {{"form", "tree_fern"}, {"height", "0.4"}, {"leaves", "12"}, {"droop", "0.1"}, {"leaf_width", "0.25"}, {"seed", "0"}, {"shading", "faceted"}}},
        {"nature.leaf_plant", {{"form", "tree_fern"}, {"height", "4.0"}, {"leaves", "4"}, {"droop", "0.7"}, {"leaf_width", "0.25"}, {"seed", "3"}, {"shading", "faceted"}}},
        {"nature.leaf_plant", {{"form", "banana"}, {"height", "0.4"}, {"leaves", "4"}, {"droop", "0.1"}, {"leaf_width", "0.25"}, {"seed", "0"}, {"shading", "smooth"}}},
        {"nature.leaf_plant", {{"form", "banana"}, {"height", "0.4"}, {"leaves", "12"}, {"droop", "0.7"}, {"leaf_width", "0.25"}, {"seed", "3"}, {"shading", "smooth"}}},
        {"nature.leaf_plant", {{"form", "banana"}, {"height", "4.0"}, {"leaves", "12"}, {"droop", "0.1"}, {"leaf_width", "0.25"}, {"seed", "0"}, {"shading", "smooth"}}},
        {"nature.leaf_plant", {{"form", "taro"}, {"height", "0.4"}, {"leaves", "4"}, {"droop", "0.1"}, {"leaf_width", "0.45"}, {"seed", "7"}, {"shading", "smooth"}}},
        {"nature.leaf_plant", {{"form", "taro"}, {"height", "4.0"}, {"leaves", "4"}, {"droop", "0.1"}, {"leaf_width", "0.25"}, {"seed", "0"}, {"shading", "smooth"}}},
        {"nature.leaf_plant", {{"form", "taro"}, {"height", "4.0"}, {"leaves", "12"}, {"droop", "0.1"}, {"leaf_width", "0.45"}, {"seed", "7"}, {"shading", "smooth"}}},
        {"nature.leaf_plant", {{"form", "strelitzia"}, {"height", "0.4"}, {"leaves", "12"}, {"droop", "0.7"}, {"leaf_width", "0.25"}, {"seed", "3"}, {"shading", "smooth"}}},
        {"nature.leaf_plant", {{"form", "strelitzia"}, {"height", "4.0"}, {"leaves", "4"}, {"droop", "0.1"}, {"leaf_width", "0.45"}, {"seed", "7"}, {"shading", "smooth"}}},
        {"nature.leaf_plant", {{"form", "fern"}, {"height", "4.0"}, {"leaves", "12"}, {"droop", "0.1"}, {"leaf_width", "0.45"}, {"seed", "7"}, {"shading", "smooth"}}},
        {"nature.succulent", {{"shading", "faceted"}}},
        {"nature.succulent", {{"form", "agave"}, {"size", "0.4"}, {"leaves", "8"}, {"spread", "20.0"}, {"seed", "0"}, {"shading", "faceted"}}},
        {"nature.succulent", {{"form", "agave"}, {"size", "0.4"}, {"leaves", "24"}, {"spread", "20.0"}, {"seed", "7"}, {"shading", "faceted"}}},
        {"nature.succulent", {{"form", "agave"}, {"size", "2.5"}, {"leaves", "24"}, {"spread", "80.0"}, {"seed", "3"}, {"shading", "faceted"}}},
        {"nature.succulent", {{"form", "aloe"}, {"size", "0.4"}, {"leaves", "24"}, {"spread", "20.0"}, {"seed", "0"}, {"shading", "faceted"}}},
        {"nature.succulent", {{"form", "aloe"}, {"size", "2.5"}, {"leaves", "8"}, {"spread", "20.0"}, {"seed", "7"}, {"shading", "faceted"}}},
        {"nature.succulent", {{"form", "yucca"}, {"size", "0.4"}, {"leaves", "8"}, {"spread", "80.0"}, {"seed", "3"}, {"shading", "faceted"}}},
        {"nature.succulent", {{"form", "yucca"}, {"size", "2.5"}, {"leaves", "8"}, {"spread", "20.0"}, {"seed", "0"}, {"shading", "faceted"}}},
        {"nature.succulent", {{"form", "agave"}, {"size", "0.4"}, {"leaves", "8"}, {"spread", "20.0"}, {"seed", "0"}, {"shading", "smooth"}}},
        {"nature.succulent", {{"form", "agave"}, {"size", "0.4"}, {"leaves", "24"}, {"spread", "20.0"}, {"seed", "7"}, {"shading", "smooth"}}},
        {"nature.succulent", {{"form", "agave"}, {"size", "2.5"}, {"leaves", "24"}, {"spread", "80.0"}, {"seed", "3"}, {"shading", "smooth"}}},
        {"nature.succulent", {{"form", "aloe"}, {"size", "0.4"}, {"leaves", "24"}, {"spread", "20.0"}, {"seed", "0"}, {"shading", "smooth"}}},
        {"nature.succulent", {{"form", "aloe"}, {"size", "2.5"}, {"leaves", "8"}, {"spread", "20.0"}, {"seed", "7"}, {"shading", "smooth"}}},
        {"nature.succulent", {{"form", "yucca"}, {"size", "0.4"}, {"leaves", "8"}, {"spread", "80.0"}, {"seed", "3"}, {"shading", "smooth"}}},
        {"nature.succulent", {{"form", "yucca"}, {"size", "2.5"}, {"leaves", "8"}, {"spread", "20.0"}, {"seed", "0"}, {"shading", "smooth"}}},
        {"nature.grass_tuft", {{"shading", "faceted"}}},
        {"nature.grass_tuft", {{"form", "grass"}, {"height", "0.2"}, {"blades", "8"}, {"spread", "0.2"}, {"seed", "0"}, {"shading", "faceted"}}},
        {"nature.grass_tuft", {{"form", "grass"}, {"height", "0.2"}, {"blades", "24"}, {"spread", "0.2"}, {"seed", "7"}, {"shading", "faceted"}}},
        {"nature.grass_tuft", {{"form", "grass"}, {"height", "2.0"}, {"blades", "24"}, {"spread", "0.8"}, {"seed", "3"}, {"shading", "faceted"}}},
        {"nature.grass_tuft", {{"form", "reed"}, {"height", "0.2"}, {"blades", "24"}, {"spread", "0.2"}, {"seed", "0"}, {"shading", "faceted"}}},
        {"nature.grass_tuft", {{"form", "reed"}, {"height", "2.0"}, {"blades", "8"}, {"spread", "0.2"}, {"seed", "7"}, {"shading", "faceted"}}},
        {"nature.grass_tuft", {{"form", "pampas"}, {"height", "0.2"}, {"blades", "8"}, {"spread", "0.8"}, {"seed", "3"}, {"shading", "faceted"}}},
        {"nature.grass_tuft", {{"form", "pampas"}, {"height", "2.0"}, {"blades", "8"}, {"spread", "0.2"}, {"seed", "0"}, {"shading", "faceted"}}},
        {"nature.grass_tuft", {{"form", "grass"}, {"height", "0.2"}, {"blades", "8"}, {"spread", "0.2"}, {"seed", "0"}, {"shading", "smooth"}}},
        {"nature.grass_tuft", {{"form", "grass"}, {"height", "0.2"}, {"blades", "24"}, {"spread", "0.2"}, {"seed", "7"}, {"shading", "smooth"}}},
        {"nature.grass_tuft", {{"form", "grass"}, {"height", "2.0"}, {"blades", "24"}, {"spread", "0.8"}, {"seed", "3"}, {"shading", "smooth"}}},
        {"nature.grass_tuft", {{"form", "reed"}, {"height", "0.2"}, {"blades", "24"}, {"spread", "0.2"}, {"seed", "0"}, {"shading", "smooth"}}},
        {"nature.grass_tuft", {{"form", "reed"}, {"height", "2.0"}, {"blades", "8"}, {"spread", "0.2"}, {"seed", "7"}, {"shading", "smooth"}}},
        {"nature.grass_tuft", {{"form", "pampas"}, {"height", "0.2"}, {"blades", "8"}, {"spread", "0.8"}, {"seed", "3"}, {"shading", "smooth"}}},
        {"nature.grass_tuft", {{"form", "pampas"}, {"height", "2.0"}, {"blades", "8"}, {"spread", "0.2"}, {"seed", "0"}, {"shading", "smooth"}}},
        {"nature.bamboo", {{"shading", "faceted"}}},
        {"nature.bamboo", {{"height", "1.0"}, {"culms", "3"}, {"radius", "0.3"}, {"lean", "0.0"}, {"cane_width", "0.07"}, {"seed", "0"}, {"shading", "faceted"}}},
        {"nature.bamboo", {{"height", "1.0"}, {"culms", "3"}, {"radius", "0.3"}, {"lean", "10.0"}, {"cane_width", "0.14"}, {"seed", "7"}, {"shading", "faceted"}}},
        {"nature.bamboo", {{"height", "1.0"}, {"culms", "16"}, {"radius", "1.0"}, {"lean", "10.0"}, {"cane_width", "0.07"}, {"seed", "3"}, {"shading", "faceted"}}},
        {"nature.bamboo", {{"height", "4.0"}, {"culms", "3"}, {"radius", "0.3"}, {"lean", "0.0"}, {"cane_width", "0.07"}, {"seed", "0"}, {"shading", "faceted"}}},
        {"nature.bamboo", {{"height", "4.0"}, {"culms", "3"}, {"radius", "0.3"}, {"lean", "10.0"}, {"cane_width", "0.14"}, {"seed", "7"}, {"shading", "faceted"}}},
        {"nature.bamboo", {{"height", "4.0"}, {"culms", "16"}, {"radius", "1.0"}, {"lean", "10.0"}, {"cane_width", "0.07"}, {"seed", "3"}, {"shading", "faceted"}}},
        {"nature.bamboo", {{"height", "1.0"}, {"culms", "3"}, {"radius", "0.3"}, {"lean", "0.0"}, {"cane_width", "0.07"}, {"seed", "0"}, {"shading", "smooth"}}},
        {"nature.bamboo", {{"height", "1.0"}, {"culms", "3"}, {"radius", "0.3"}, {"lean", "10.0"}, {"cane_width", "0.14"}, {"seed", "7"}, {"shading", "smooth"}}},
        {"nature.bamboo", {{"height", "1.0"}, {"culms", "16"}, {"radius", "1.0"}, {"lean", "10.0"}, {"cane_width", "0.07"}, {"seed", "3"}, {"shading", "smooth"}}},
        {"nature.bamboo", {{"height", "4.0"}, {"culms", "3"}, {"radius", "0.3"}, {"lean", "0.0"}, {"cane_width", "0.07"}, {"seed", "0"}, {"shading", "smooth"}}},
        {"nature.bamboo", {{"height", "4.0"}, {"culms", "3"}, {"radius", "0.3"}, {"lean", "10.0"}, {"cane_width", "0.14"}, {"seed", "7"}, {"shading", "smooth"}}},
        {"nature.bamboo", {{"height", "4.0"}, {"culms", "16"}, {"radius", "1.0"}, {"lean", "10.0"}, {"cane_width", "0.07"}, {"seed", "3"}, {"shading", "smooth"}}}
    };
    const auto apply = [](editor::Kit_parameter_values& values, const char* name, const char* text) -> bool {
        if (values.set_enum(name, text)) {
            return true;
        }
        const std::string_view view{text};
        if (view.find('.') == std::string_view::npos) {
            return values.set_int(name, std::stoi(std::string{view}));
        }
        return values.set_float(name, std::stof(std::string{view}));
    };
    for (const Form& form : forms) {
        editor::Kit_parameter_values values = defaults(get_shape(form.shape_id));
        std::string                  label  = form.shape_id;
        for (const std::pair<const char*, const char*>& value : form.values) {
            ASSERT_TRUE(apply(values, value.first, value.second)) << form.shape_id << " " << value.first;
            label += fmt::format(" {}={}", value.first, value.second);
        }
        expect_form_texcoords(label, values);
        const editor::Kit_mesh_report mesh_report = editor::check_kit_shape(values);
        EXPECT_TRUE(mesh_report.is_valid()) << label << ": " << (mesh_report.problems.empty() ? std::string{"none"} : mesh_report.problems.front());
    }
}

// The directions of a generated mesh's map, per facet.
namespace {

class Mapped_facet
{
public:
    std::vector<glm::vec3> positions;
    std::vector<glm::vec2> texcoords;
    glm::vec3              normal{0.0f};
    glm::vec3              dp_du {0.0f}; // the direction of the metres growing along u
    glm::vec3              dp_dv {0.0f};
    uint32_t               slot  {0};
};

[[nodiscard]] auto get_mapped_facets(const GEO::Mesh& mesh) -> std::vector<Mapped_facet>
{
    erhe::geometry::Attribute_present<GEO::vec2f> texcoord{mesh.facet_corners.attributes(), erhe::geometry::Attribute_descriptors::s_texcoord_0};
    std::vector<uint32_t> slots;
    editor::read_kit_facet_slots(mesh, slots);
    std::vector<Mapped_facet> facets;
    for (GEO::index_t f = 0; f < mesh.facets.nb(); ++f) {
        Mapped_facet facet;
        facet.slot = slots[f];
        for (GEO::index_t c = 0, count = mesh.facets.nb_vertices(f); c < count; ++c) {
            const GEO::vec3f p = erhe::geometry::get_pointf(mesh.vertices, mesh.facets.vertex(f, c));
            const GEO::vec2f t = texcoord.get(mesh.facets.corner(f, c));
            facet.positions.push_back(glm::vec3{p.x, p.y, p.z});
            facet.texcoords.push_back(glm::vec2{t.x, t.y});
        }
        const glm::vec3 e1  = facet.positions[1] - facet.positions[0];
        const glm::vec3 e2  = facet.positions[2] - facet.positions[0];
        const glm::vec2 d1  = facet.texcoords[1] - facet.texcoords[0];
        const glm::vec2 d2  = facet.texcoords[2] - facet.texcoords[0];
        const float     det = (d1.x * d2.y) - (d2.x * d1.y);
        const glm::vec3 cross = glm::cross(e1, e2);
        if ((std::abs(det) < 1.0e-9f) || (glm::length(cross) < 1.0e-9f)) {
            continue; // no direction to read
        }
        facet.normal = glm::normalize(cross);
        facet.dp_du  = glm::normalize(((e1 * d2.y) - (e2 * d1.y)) / det);
        facet.dp_dv  = glm::normalize(((e2 * d1.x) - (e1 * d2.x)) / det);
        facets.push_back(std::move(facet));
    }
    return facets;
}

[[nodiscard]] auto get_min_y(const Mapped_facet& facet) -> float
{
    float low = std::numeric_limits<float>::max();
    for (const glm::vec3& p : facet.positions) {
        low = std::min(low, p.y);
    }
    return low;
}

[[nodiscard]] auto get_max_y(const Mapped_facet& facet) -> float
{
    float high = std::numeric_limits<float>::lowest();
    for (const glm::vec3& p : facet.positions) {
        high = std::max(high, p.y);
    }
    return high;
}

[[nodiscard]] auto generate_values(const editor::Kit_parameter_values& values) -> std::unique_ptr<GEO::Mesh>
{
    std::unique_ptr<GEO::Mesh> mesh = std::make_unique<GEO::Mesh>(3, true);
    values.get_shape()->generator(values, *mesh);
    return mesh;
}

} // anonymous namespace

// Hand-made map directions: a box mapped upright again would pass every check, so each claim of a direction is read here.
TEST(Kit_texcoords, c7_bridge_pier_shaft_maps_along_y_and_its_plinth_along_z)
{
    editor::Kit_parameter_values values = defaults(get_shape("architecture.bridge_deck"));
    ASSERT_TRUE(values.set_enum("supports", "piers"));
    const std::unique_ptr<GEO::Mesh>  mesh   = generate_values(values);
    const std::vector<Mapped_facet>   facets = get_mapped_facets(*mesh);
    std::size_t shaft_facets  = 0;
    std::size_t plinth_facets = 0;
    for (const Mapped_facet& facet : facets) {
        if (std::abs(facet.normal.y) > 0.1f) {
            continue;
        }
        const float low  = get_min_y(facet);
        const float high = get_max_y(facet);
        if ((low < 1.0e-5f) && (high < 0.3f) && (std::abs(facet.normal.x) > 0.99f)) {
            // The plinth: its long faces run along Z.
            ++plinth_facets;
            EXPECT_GT(std::abs(facet.dp_du.z), 0.99f) << "plinth facet at y " << low << " - " << high;
        } else if ((low > 1.0e-5f) && (low < 0.2f) && ((high - low) > 0.3f)) {
            // The shaft: standing on it, its long faces run along Y.
            ++shaft_facets;
            EXPECT_GT(std::abs(facet.dp_du.y), 0.99f) << "shaft facet at y " << low << " - " << high;
        }
    }
    EXPECT_GE(plinth_facets, 4u);
    EXPECT_GE(shaft_facets,  4u);
}

TEST(Kit_texcoords, c7_buttress_drip_courses_map_along_x)
{
    const std::unique_ptr<GEO::Mesh> mesh = generate_values(defaults(get_shape("architecture.buttress")));
    std::size_t courses = 0;
    for (const Mapped_facet& facet : get_mapped_facets(*mesh)) {
        // The trim slot holds the drip courses: boxes along X, whose four long faces map u along X.
        if ((facet.slot != 1u) || (std::abs(facet.normal.x) > 0.1f)) {
            continue;
        }
        ++courses;
        EXPECT_GT(std::abs(facet.dp_du.x), 0.99f);
    }
    EXPECT_GE(courses, 4u);
}

TEST(Kit_texcoords, c4_tunnel_bore_maps_u_along_x_and_does_not_follow_segments)
{
    // The bore's facets, by the corners (position, texcoord) of the facets that stand inside the bore's width.
    const auto get_bore = [](const int segments, float& out_half) -> std::vector<std::pair<glm::vec3, glm::vec2>> {
        editor::Kit_parameter_values values = defaults(get_shape("architecture.tunnel"));
        EXPECT_TRUE(values.set_int("segments", segments));
        out_half = 0.5f * values.get_float("bore_width");
        const std::unique_ptr<GEO::Mesh> mesh = generate_values(values);
        std::vector<std::pair<glm::vec3, glm::vec2>> corners;
        for (const Mapped_facet& facet : get_mapped_facets(*mesh)) {
            bool inside = (std::abs(facet.normal.x) < 0.1f);
            for (const glm::vec3& p : facet.positions) {
                inside = inside && (std::abs(p.z) < (out_half + 1.0e-4f));
            }
            if (!inside) {
                continue;
            }
            EXPECT_GT(std::abs(facet.dp_du.x), 0.99f);
            for (std::size_t i = 0; i < facet.positions.size(); ++i) {
                corners.emplace_back(facet.positions[i], facet.texcoords[i]);
            }
        }
        return corners;
    };
    float half = 0.0f;
    const std::vector<std::pair<glm::vec3, glm::vec2>> coarse = get_bore(8,  half);
    const std::vector<std::pair<glm::vec3, glm::vec2>> fine   = get_bore(16, half);
    ASSERT_FALSE(coarse.empty());
    ASSERT_FALSE(fine.empty());
    // Where a corner of the coarse bore stands, the fine bore has a corner with the same coordinates.
    std::size_t matched = 0;
    for (const std::pair<glm::vec3, glm::vec2>& corner : coarse) {
        for (const std::pair<glm::vec3, glm::vec2>& other : fine) {
            if ((glm::length(other.first - corner.first) < 1.0e-4f) && (glm::length(other.second - corner.second) < 1.0e-3f)) {
                ++matched;
                break;
            }
        }
    }
    EXPECT_EQ(matched, coarse.size()) << matched << " of " << coarse.size() << " corners";
}

TEST(Kit_texcoords, c5_bolt_shank_v_continues_across_the_turns)
{
    editor::Kit_parameter_values values = defaults(get_shape("machine.bolt"));
    ASSERT_TRUE(values.set_enum("thread_style", "helix"));
    const float root_radius = 0.84f * 0.5f * values.get_float("diameter");
    // The roots of the thread by their angle: the same angle on every turn.
    std::map<std::pair<int, int>, std::map<int, float>> by_angle; // (x, z in 0.1 mm) -> y in 0.1 mm -> v
    const std::unique_ptr<GEO::Mesh> mesh = generate_values(values);
    for (const Mapped_facet& facet : get_mapped_facets(*mesh)) {
        if (std::abs(facet.normal.z) > 0.99f) {
            continue; // the thread's start and end faces
        }
        for (std::size_t i = 0; i < facet.positions.size(); ++i) {
            const glm::vec3& p = facet.positions[i];
            if (std::abs(std::hypot(p.x, p.z) - root_radius) < 1.0e-5f) {
                by_angle[{static_cast<int>(std::lround(p.x * 1.0e4f)), static_cast<int>(std::lround(p.z * 1.0e4f))}][static_cast<int>(std::lround(p.y * 1.0e4f))] = facet.texcoords[i].y;
            }
        }
    }
    std::size_t checked = 0;
    for (const auto& [angle, turns] : by_angle) {
        if (turns.size() < 4) {
            continue;
        }
        // v falls by the same profile length from each turn's root to the next one up.
        std::vector<float> steps;
        for (auto it = turns.begin(); std::next(it) != turns.end(); ++it) {
            steps.push_back(it->second - std::next(it)->second);
        }
        for (const float step : steps) {
            EXPECT_GT(step, 0.0f);
        }
        EXPECT_NEAR(steps[0], steps[1], 1.0e-3f);
        ++checked;
    }
    EXPECT_GE(checked, 4u);
}

TEST(Kit_texcoords, c4_boat_rim_seam_at_the_stem_is_a_whole_tile)
{
    const std::unique_ptr<GEO::Mesh> mesh   = generate_values(defaults(get_shape("harbour.boat")));
    const std::vector<Mapped_facet>  facets = get_mapped_facets(*mesh);
    // The stem's top: the highest point of the farthest-toward-+X vertices.
    glm::vec3 stem{std::numeric_limits<float>::lowest()};
    for (const Mapped_facet& facet : facets) {
        for (const glm::vec3& p : facet.positions) {
            if ((p.x > (stem.x + 1.0e-4f)) || ((std::abs(p.x - stem.x) < 1.0e-4f) && (p.y > stem.y))) {
                stem = p;
            }
        }
    }
    std::vector<glm::vec2> at_stem;
    for (const Mapped_facet& facet : facets) {
        for (std::size_t i = 0; i < facet.positions.size(); ++i) {
            if (glm::length(facet.positions[i] - stem) < 1.0e-4f) {
                at_stem.push_back(facet.texcoords[i]);
            }
        }
    }
    // The two gunwales meet there one tile apart along s: every corner at the stem takes one of two s values one tile
    // apart, and both sides reach the rim's top edge at the same t.
    ASSERT_GE(at_stem.size(), 2u);
    std::vector<float> s_values;
    for (const glm::vec2& t : at_stem) {
        if (std::none_of(s_values.begin(), s_values.end(), [&t](const float s) { return std::abs(s - t.x) < 1.0e-4f; })) {
            s_values.push_back(t.x);
        }
    }
    ASSERT_EQ(s_values.size(), 2u) << at_stem.size() << " corners at the stem";
    EXPECT_NEAR(std::abs(s_values[0] - s_values[1]), 1.0f, 1.0e-4f);
    float top_t = std::numeric_limits<float>::max();
    for (const glm::vec2& t : at_stem) {
        top_t = std::min(top_t, t.y);
    }
    for (const float s : s_values) {
        EXPECT_TRUE(std::any_of(at_stem.begin(), at_stem.end(), [s, top_t](const glm::vec2& t) {
            return (std::abs(t.x - s) < 1.0e-4f) && (std::abs(t.y - top_t) < 1.0e-4f);
        })) << s;
    }
}

// The hill's crest and outcrops stand by angle (T9): the same at the fewest and the most columns.
TEST(Kit_texcoords, c9_hill_crest_and_rocks_do_not_follow_segments)
{
    editor::Kit_parameter_values few  = defaults(get_shape("nature.hill"));
    editor::Kit_parameter_values many = few;
    ASSERT_TRUE(few.set_int("segments", 8));
    ASSERT_TRUE(many.set_int("segments", 40));
    const std::unique_ptr<GEO::Mesh> few_mesh  = generate_values(few);
    const std::unique_ptr<GEO::Mesh> many_mesh = generate_values(many);
    std::vector<uint32_t> few_slots;
    std::vector<uint32_t> many_slots;
    editor::read_kit_facet_slots(*few_mesh, few_slots);
    editor::read_kit_facet_slots(*many_mesh, many_slots);
    // The highest grass vertex is the crest; the rocks' vertices, in order, are the same rocks.
    const auto get_crest = [](const GEO::Mesh& mesh, const std::vector<uint32_t>& slots) -> glm::vec3 {
        glm::vec3 crest{0.0f, std::numeric_limits<float>::lowest(), 0.0f};
        for (GEO::index_t f = 0; f < mesh.facets.nb(); ++f) {
            if (slots[f] != 0) {
                continue;
            }
            for (GEO::index_t c = 0; c < mesh.facets.nb_vertices(f); ++c) {
                const GEO::vec3f p = erhe::geometry::get_pointf(mesh.vertices, mesh.facets.vertex(f, c));
                if (p.y > crest.y) {
                    crest = glm::vec3{p.x, p.y, p.z};
                }
            }
        }
        return crest;
    };
    // The rocks' corners in order: position and texture coordinate.
    const auto get_rock_corners = [](const GEO::Mesh& mesh, const std::vector<uint32_t>& slots) -> std::vector<std::pair<glm::vec3, glm::vec2>> {
        erhe::geometry::Attribute_present<GEO::vec2f> texcoord{mesh.facet_corners.attributes(), erhe::geometry::Attribute_descriptors::s_texcoord_0};
        std::vector<std::pair<glm::vec3, glm::vec2>> corners;
        for (GEO::index_t f = 0; f < mesh.facets.nb(); ++f) {
            if (slots[f] != 1) {
                continue;
            }
            for (GEO::index_t c = 0; c < mesh.facets.nb_vertices(f); ++c) {
                const GEO::vec3f p = erhe::geometry::get_pointf(mesh.vertices, mesh.facets.vertex(f, c));
                const GEO::vec2f t = texcoord.get(mesh.facets.corner(f, c));
                corners.emplace_back(glm::vec3{p.x, p.y, p.z}, glm::vec2{t.x, t.y});
            }
        }
        return corners;
    };
    const glm::vec3 few_crest  = get_crest(*few_mesh, few_slots);
    const glm::vec3 many_crest = get_crest(*many_mesh, many_slots);
    EXPECT_NEAR(few_crest.x, many_crest.x, 1.0e-4f);
    EXPECT_NEAR(few_crest.z, many_crest.z, 1.0e-4f);
    const std::vector<std::pair<glm::vec3, glm::vec2>> few_rocks  = get_rock_corners(*few_mesh, few_slots);
    const std::vector<std::pair<glm::vec3, glm::vec2>> many_rocks = get_rock_corners(*many_mesh, many_slots);
    ASSERT_FALSE(few_rocks.empty());
    ASSERT_EQ(few_rocks.size(), many_rocks.size());
    for (std::size_t i = 0; i < few_rocks.size(); ++i) {
        EXPECT_NEAR(glm::length(few_rocks[i].first  - many_rocks[i].first),  0.0f, 1.0e-3f) << i;
        EXPECT_NEAR(glm::length(few_rocks[i].second - many_rocks[i].second), 0.0f, 1.0e-3f) << i;
    }
}

// The hard creases of flat-faced parts (sheared braces, merlons, roof courses and hips, a broken wall's break, the door's
// walls), the leaf shells' walls, the roof slab's and the rock arch's whole periods: their forms in both shadings.
TEST(Kit_texcoords, r4f2_forms)
{
    class Form
    {
    public:
        const char* shape_id;
        const char* settings; // "name=value ...", applied over the defaults
    };
    const std::array<Form, 20> forms{{
        {"architecture.roof",       "form=hip shading=smooth"},
        {"architecture.roof",       "form=pyramid curve=0.3 shading=smooth"},
        {"architecture.roof",       "form=gable shading=smooth"},
        {"architecture.roof",       "form=shed pitch=60.0"},
        {"architecture.roof",       "form=gable pitch=60.0 shading=smooth"},
        {"architecture.roof",       "form=hip pitch=60.0 shading=smooth"},
        {"architecture.door_wall",  "shading=smooth"},
        {"architecture.door_wall",  "length=2.0 shading=smooth"},
        {"architecture.battlement", "merlon=swallowtail shading=smooth"},
        {"architecture.battlement", "merlon=pointed shading=smooth"},
        {"ruin.broken_wall",        "break=jagged steps=24 shading=smooth"},
        {"traversal.trestle",       "braces=3 splay=15.0 shading=smooth"},
        {"traversal.scaffold",      "braces=single levels=6 shading=smooth"},
        {"harbour.crane",           "form=tower shading=smooth"},
        {"industrial.truss",        "pattern=cross bays=16 shading=smooth"},
        {"industrial.truss",        "pattern=warren bays=16 shading=smooth"},
        {"nature.rock_arch",        "roughness=0.9 seed=17 shading=smooth"},
        {"nature.rock_arch",        "segments=24 seed=17"},
        {"nature.palm_shrub",       "seed=17"},
        {"nature.palm_shrub",       "species=palmetto fronds=16 seed=17 shading=smooth"}
    }};
    const auto apply = [](editor::Kit_parameter_values& values, const std::string& name, const std::string& text) -> bool {
        if (values.set_enum(name, text)) {
            return true;
        }
        if (text.find('.') == std::string::npos) {
            return values.set_int(name, std::stoi(text));
        }
        return values.set_float(name, std::stof(text));
    };
    for (const Form& form : forms) {
        editor::Kit_parameter_values values = defaults(get_shape(form.shape_id));
        const std::string            settings{form.settings};
        std::size_t                  at = 0;
        while (at < settings.size()) {
            const std::size_t end   = std::min(settings.find(' ', at), settings.size());
            const std::string item  = settings.substr(at, end - at);
            const std::size_t equal = item.find('=');
            ASSERT_NE(equal, std::string::npos) << item;
            EXPECT_TRUE(apply(values, item.substr(0, equal), item.substr(equal + 1))) << form.shape_id << " " << item;
            at = end + 1;
        }
        expect_form_texcoords(fmt::format("{} {}", form.shape_id, form.settings), values);
        const editor::Kit_mesh_report mesh_report = editor::check_kit_shape(values);
        EXPECT_TRUE(mesh_report.is_valid()) << form.shape_id << " " << form.settings << ": " << (mesh_report.problems.empty() ? std::string{"none"} : mesh_report.problems.front());
    }
}

// Writes logs/kit_texcoord_survey.txt: the work list of the units that give shapes their coordinates.
TEST(Kit_texcoords, DISABLED_survey)
{
    std::filesystem::create_directories("logs");
    std::FILE* file = std::fopen("logs/kit_texcoord_survey.txt", "wb");
    ASSERT_NE(file, nullptr);
    const std::string header = "# id | row (batch index of the rows tables) | facets | K1 missing | K2 zero area | K3 mirrored | K4 density (extreme) | K4 taper | K5 discontinuous (whole seams, fractional seams) | K5 pole | K6 tangents | K7 bounds | setup\n";
    std::fwrite(header.data(), 1, header.size(), file);
    const std::vector<Kit_shape_rows>& batches = get_all_rows();
    for (std::size_t batch = 0; batch < batches.size(); ++batch) {
        for (const std::string& id : batches[batch].shapes) {
            const Kit_shape_definition& shape  = get_shape(id.c_str());
            const Kit_texcoord_report   report = editor::check_kit_shape_texcoords(defaults(shape));
            const std::string line = fmt::format(
                "{} | {} | {} | {} | {} | {} | {} ({}) | {} | {} ({}, {}) | {} | {} | {} | {}\n",
                id, batch, report.facet_count, report.missing, report.zero_area, report.mirrored,
                report.density, report.extreme_stretch, report.taper,
                report.discontinuous, report.whole_seams, report.fractional_seams, report.pole, report.tangents, report.detail_bounds, report.setup
            );
            std::fwrite(line.data(), 1, line.size(), file);
        }
    }
    std::fclose(file);
}

// Writes logs/kit_brush_build_time.txt: the fastest of a few builds of the whole geometry and the part geometries of the
// three shapes with the most triangles at their defaults, with no, final and preview tangents, and the tangent call
// alone on the whole geometry (units A3 and A3b of doc/plans/level_kit_texcoords.md).
TEST(Kit_texcoords, DISABLED_brush_build_time)
{
    constexpr int c_runs = 20;
    std::vector<std::pair<unsigned int, const Kit_shape_definition*>> by_triangles;
    for (const Kit_shape_definition& shape : get_library().get_shapes()) {
        const std::unique_ptr<GEO::Mesh> mesh = generate(defaults(shape));
        by_triangles.emplace_back(editor::count_kit_triangles(*mesh), &shape);
    }
    std::sort(by_triangles.begin(), by_triangles.end(), [](const std::pair<unsigned int, const Kit_shape_definition*>& lhs, const std::pair<unsigned int, const Kit_shape_definition*>& rhs) { return lhs.first > rhs.first; });
    std::filesystem::create_directories("logs");
    std::FILE* file = std::fopen("logs/kit_brush_build_time.txt", "wb");
    ASSERT_NE(file, nullptr);
    for (std::size_t i = 0; (i < 3) && (i < by_triangles.size()); ++i) {
        const Kit_shape_definition&        shape  = *by_triangles[i].second;
        const editor::Kit_parameter_values values = defaults(shape);
        for (const editor::Kit_tangents tangents : {editor::Kit_tangents::none, editor::Kit_tangents::final, editor::Kit_tangents::preview}) {
            double best_whole = std::numeric_limits<double>::max();
            double best_parts = std::numeric_limits<double>::max();
            for (int run = 0; run < c_runs; ++run) {
                const std::chrono::steady_clock::time_point t0 = std::chrono::steady_clock::now();
                const std::shared_ptr<erhe::geometry::Geometry> geometry = editor::make_kit_geometry(values, tangents);
                const std::chrono::steady_clock::time_point t1 = std::chrono::steady_clock::now();
                std::vector<std::shared_ptr<erhe::geometry::Geometry>> parts;
                if (shape.material_slots.size() > 1) {
                    EXPECT_TRUE(editor::make_kit_part_geometries(values, parts, tangents).empty());
                }
                const std::chrono::steady_clock::time_point t2 = std::chrono::steady_clock::now();
                best_whole = std::min(best_whole, std::chrono::duration<double, std::milli>(t1 - t0).count());
                best_parts = std::min(best_parts, std::chrono::duration<double, std::milli>(t2 - t1).count());
            }
            const std::string line = fmt::format(
                "{} | {} triangles | {} slots | {} | whole {:.2f} ms | parts {:.2f} ms | total {:.2f} ms\n",
                shape.id, by_triangles[i].first, shape.material_slots.size(),
                (tangents == editor::Kit_tangents::final) ? "final" : (tangents == editor::Kit_tangents::preview) ? "preview" : "none",
                best_whole, best_parts, best_whole + best_parts
            );
            std::fwrite(line.data(), 1, line.size(), file);
        }
        const std::shared_ptr<erhe::geometry::Geometry> geometry = editor::make_kit_geometry(values, editor::Kit_tangents::none);
        for (const erhe::geometry::Tangent_method method : {erhe::geometry::Tangent_method::mikktspace, erhe::geometry::Tangent_method::accumulated}) {
            double best = std::numeric_limits<double>::max();
            for (int run = 0; run < c_runs; ++run) {
                const std::chrono::steady_clock::time_point t0 = std::chrono::steady_clock::now();
                static_cast<void>(erhe::geometry::compute_mesh_tangents(geometry->get_mesh(), {.texcoord_usage_index = 0, .method = method}));
                const std::chrono::steady_clock::time_point t1 = std::chrono::steady_clock::now();
                best = std::min(best, std::chrono::duration<double, std::milli>(t1 - t0).count());
            }
            const std::string line = fmt::format(
                "{} | compute_mesh_tangents() on the whole geometry | {} | {:.2f} ms\n",
                shape.id, (method == erhe::geometry::Tangent_method::mikktspace) ? "mikktspace" : "accumulated", best
            );
            std::fwrite(line.data(), 1, line.size(), file);
        }
    }
    std::fclose(file);
}

// Writes logs/kit_tangent_compare.txt: per shape at its defaults, the angle between the accumulated method's corner
// tangents and MikkTSpace's on the final whole geometry, and the corners whose w or presence differ (unit A3b).
TEST(Kit_texcoords, DISABLED_tangent_compare)
{
    std::filesystem::create_directories("logs");
    std::FILE* file = std::fopen("logs/kit_tangent_compare.txt", "wb");
    ASSERT_NE(file, nullptr);
    const std::string header = "# id | corners compared | max angle (degrees) | mean angle (degrees) | corners over 5 degrees | w differs | presence differs\n";
    std::fwrite(header.data(), 1, header.size(), file);
    std::vector<std::optional<GEO::vec4f>> reference;
    for (const Kit_shape_definition& shape : get_library().get_shapes()) {
        const std::shared_ptr<erhe::geometry::Geometry> geometry   = editor::make_kit_geometry(defaults(shape), editor::Kit_tangents::final);
        GEO::Mesh&                                      mesh       = geometry->get_mesh();
        erhe::geometry::Mesh_attributes&                attributes = geometry->get_attributes();
        reference.clear();
        for (GEO::index_t corner = 0; corner < mesh.facet_corners.nb(); ++corner) {
            reference.push_back(attributes.corner_tangent.try_get(corner));
        }
        attributes.corner_tangent.clear();
        static_cast<void>(erhe::geometry::compute_mesh_tangents(mesh, {.texcoord_usage_index = 0, .method = erhe::geometry::Tangent_method::accumulated}));
        std::size_t compared  = 0;
        std::size_t over_5    = 0;
        std::size_t w_differs = 0;
        std::size_t presence  = 0;
        double      max_angle = 0.0;
        double      sum_angle = 0.0;
        for (GEO::index_t corner = 0; corner < mesh.facet_corners.nb(); ++corner) {
            const std::optional<GEO::vec4f> accumulated = attributes.corner_tangent.try_get(corner);
            if (accumulated.has_value() != reference[corner].has_value()) {
                ++presence;
                continue;
            }
            if (!accumulated.has_value()) {
                continue;
            }
            const GEO::vec4f a      = accumulated.value();
            const GEO::vec4f b      = reference[corner].value();
            const double     cosine = GEO::dot(GEO::normalize(GEO::vec3f{a.x, a.y, a.z}), GEO::normalize(GEO::vec3f{b.x, b.y, b.z}));
            const double     angle  = glm::degrees(std::acos(std::clamp(cosine, -1.0, 1.0)));
            max_angle = std::max(max_angle, angle);
            sum_angle += angle;
            if (angle > 5.0) {
                ++over_5;
            }
            if (a.w != b.w) {
                ++w_differs;
            }
            ++compared;
        }
        const std::string line = fmt::format(
            "{} | {} | {:.3f} | {:.4f} | {} | {} | {}\n",
            shape.id, compared, max_angle, (compared > 0) ? (sum_angle / static_cast<double>(compared)) : 0.0, over_5, w_differs, presence
        );
        std::fwrite(line.data(), 1, line.size(), file);
    }
    std::fclose(file);
}
