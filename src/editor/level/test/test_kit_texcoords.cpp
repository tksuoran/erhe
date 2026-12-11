#include "kit_shape_test_support.hpp"

#include "level/kit_mesh_builder.hpp"
#include "level/kit_shape.hpp"
#include "level/kit_shape_checks.hpp"

#include <fmt/format.h>
#include <geogram/mesh/mesh.h>
#include <glm/glm.hpp>
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <span>
#include <string>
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

auto check(const GEO::Mesh& mesh, const Kit_normal_style style = Kit_normal_style::smooth) -> Kit_texcoord_report
{
    return editor::check_kit_texcoords(mesh, style, 80.0f);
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
    const std::array<glm::vec2, 4> stretched_v{glm::vec2{0.0f, 0.0f}, glm::vec2{1.0f, 0.0f}, glm::vec2{1.0f, -2.0f}, glm::vec2{0.0f, -2.0f}};
    EXPECT_EQ(check(*make_quad(stretched_v, Kit_texture_kind::metric)).density, 1u);
    // Extreme: beyond the factor 4, counted in both.
    const Kit_texcoord_report extreme = check(*make_quad(unit_params(0.0f, 5.0f), Kit_texture_kind::metric));
    EXPECT_EQ(extreme.extreme_stretch, 1u);
    EXPECT_EQ(extreme.density, 1u);
    EXPECT_EQ(check(*make_quad(unit_params(0.0f, 2.0f), Kit_texture_kind::metric)).extreme_stretch, 0u);
    // Fitted: skipped.
    const Kit_texcoord_report fitted = check(*make_quad(unit_params(0.0f, 100.0f), Kit_texture_kind::fitted));
    EXPECT_EQ(fitted.density, 0u);
    EXPECT_EQ(fitted.extreme_stretch, 0u);
}

TEST(Kit_texcoords, k5_continuity_and_seams)
{
    const auto make_pair = [](const std::array<glm::vec2, 4>& second, const uint32_t second_slot) -> std::unique_ptr<GEO::Mesh> {
        Kit_mesh_builder builder;
        add_quad_at(builder, 0.0f, unit_params(0.0f));
        builder.set_slot(second_slot);
        // The second quad shares the first's edge at x = 1: its vertices 2 and 3.
        add_quad_at(builder, 1.0f, second, 2, 3);
        std::unique_ptr<GEO::Mesh> mesh = std::make_unique<GEO::Mesh>(3, true);
        builder.write(*mesh);
        return mesh;
    };
    // Continuous.
    {
        const Kit_texcoord_report report = check(*make_pair(unit_params(1.0f), 0));
        EXPECT_EQ(report.discontinuous, 0u);
        EXPECT_EQ(report.seams, 0u);
    }
    // A u translation equal at both ends is a seam, counted and not a failure.
    {
        const Kit_texcoord_report report = check(*make_pair(unit_params(3.0f), 0));
        EXPECT_EQ(report.discontinuous, 0u);
        EXPECT_EQ(report.seams, 1u);
    }
    // A shift along v, or a shift that differs at the two ends, fails.
    {
        std::array<glm::vec2, 4> up = unit_params(1.0f);
        for (glm::vec2& t : up) { t.y += 0.5f; }
        EXPECT_EQ(check(*make_pair(up, 0)).discontinuous, 1u);
        std::array<glm::vec2, 4> skew = unit_params(1.0f);
        skew[0].x += 0.5f;
        EXPECT_EQ(check(*make_pair(skew, 0)).discontinuous, 1u);
    }
    // A faceted shape and a pair of two slots are not smooth edges.
    EXPECT_EQ(check(*make_pair(unit_params(3.0f), 0), Kit_normal_style::faceted).seams, 0u);
    EXPECT_EQ(check(*make_pair(unit_params(3.0f), 1)).seams, 0u);
    EXPECT_EQ(check(*make_pair(unit_params(3.0f), 1)).discontinuous, 0u);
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
    EXPECT_EQ(check(mesh, Kit_normal_style::smooth).discontinuous, 0u);
    EXPECT_EQ(check(mesh, Kit_normal_style::smooth).seams, 0u);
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
}

// The checks over the shapes of the rows at their defaults; the enforced shapes must pass.
TEST(Kit_texcoords, every_shape_of_the_rows)
{
    const std::vector<std::string>& enforced = get_texcoord_enforced_shapes();
    for (const Kit_shape_definition& shape : get_library().get_shapes()) {
        if (std::find(enforced.begin(), enforced.end(), shape.id) == enforced.end()) {
            continue;
        }
        const Kit_texcoord_report report = editor::check_kit_shape_texcoords(defaults(shape));
        EXPECT_TRUE(report.is_valid()) << shape.id << ": " << report.failure_count() << " failures, first: " << (report.problems.empty() ? std::string{"none"} : report.problems.front());
    }
}

// Writes logs/kit_texcoord_survey.txt: the work list of the units that give shapes their coordinates.
TEST(Kit_texcoords, DISABLED_survey)
{
    std::filesystem::create_directories("logs");
    std::FILE* file = std::fopen("logs/kit_texcoord_survey.txt", "wb");
    ASSERT_NE(file, nullptr);
    const std::string header = "# id | row (batch index of the rows tables) | facets | K1 missing | K2 zero area | K3 mirrored | K4 density (extreme) | K5 discontinuous (seams) | K7 bounds\n";
    std::fwrite(header.data(), 1, header.size(), file);
    const std::vector<Kit_shape_rows>& batches = get_all_rows();
    for (std::size_t batch = 0; batch < batches.size(); ++batch) {
        for (const std::string& id : batches[batch].shapes) {
            const Kit_shape_definition& shape  = get_shape(id.c_str());
            const Kit_texcoord_report   report = editor::check_kit_shape_texcoords(defaults(shape));
            const std::string line = fmt::format(
                "{} | {} | {} | {} | {} | {} | {} ({}) | {} ({}) | {}\n",
                id, batch, report.facet_count, report.missing, report.zero_area, report.mirrored,
                report.density, report.extreme_stretch, report.discontinuous, report.seams, report.detail_bounds
            );
            std::fwrite(line.data(), 1, line.size(), file);
        }
    }
    std::fclose(file);
}
