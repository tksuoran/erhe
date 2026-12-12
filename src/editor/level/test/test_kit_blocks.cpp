#include "level/kit_blocks.hpp"
#include "level/kit_leaf.hpp"
#include "level/kit_mesh_builder.hpp"
#include "level/kit_shape.hpp"
#include "level/kit_shape_checks.hpp"

#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/shapes/sweep.hpp"
#include "erhe_math/curve_path.hpp"

#include <geogram/mesh/mesh.h>
#include <glm/glm.hpp>
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace {

using namespace editor;

constexpr float pi = std::numbers::pi_v<float>;

class Written_corner
{
public:
    uint32_t  vertex{0};
    glm::vec3 position{0.0f};
    bool      has_texcoord{false};
    glm::vec2 texcoord{0.0f};
};

class Written_mesh
{
public:
    explicit Written_mesh(const Kit_mesh_builder& builder)
    {
        builder.write(mesh);
        read_kit_facet_texture_kinds(mesh, kinds);
        GEO::AttributesManager& attributes = mesh.facet_corners.attributes();
        const bool has_attribute = attributes.is_defined(erhe::geometry::Attribute_descriptors::s_texcoord_0.present_name);
        std::optional<erhe::geometry::Attribute_present<GEO::vec2f>> texcoord;
        if (has_attribute) {
            texcoord.emplace(attributes, erhe::geometry::Attribute_descriptors::s_texcoord_0);
        }
        for (GEO::index_t f = 0, end = mesh.facets.nb(); f < end; ++f) {
            std::vector<Written_corner> corners;
            for (GEO::index_t c = 0, count = mesh.facets.nb_vertices(f); c < count; ++c) {
                Written_corner corner;
                corner.vertex   = static_cast<uint32_t>(mesh.facets.vertex(f, c));
                const GEO::vec3f p = erhe::geometry::get_pointf(mesh.vertices, corner.vertex);
                corner.position = glm::vec3{p.x, p.y, p.z};
                const GEO::index_t mesh_corner = mesh.facets.corner(f, c);
                if (texcoord.has_value() && texcoord->has(mesh_corner)) {
                    const GEO::vec2f t = texcoord->get(mesh_corner);
                    corner.has_texcoord = true;
                    corner.texcoord     = glm::vec2{t.x, t.y};
                }
                corners.push_back(corner);
            }
            facets.push_back(corners);
        }
    }

    [[nodiscard]] auto get_triangle_count() const -> std::size_t
    {
        std::size_t count = 0;
        for (const std::vector<Written_corner>& facet : facets) {
            count += facet.size() - 2;
        }
        return count;
    }

    // The texture coordinates of the corners of a vertex on the facets before facet_end.
    [[nodiscard]] auto get_vertex_texcoords(const uint32_t vertex, const std::size_t facet_end) const -> std::vector<glm::vec2>
    {
        std::vector<glm::vec2> result;
        for (std::size_t f = 0; f < facet_end; ++f) {
            for (const Written_corner& corner : facets[f]) {
                if (corner.vertex == vertex) {
                    result.push_back(corner.texcoord);
                }
            }
        }
        return result;
    }

    [[nodiscard]] auto get_bounds() const -> std::array<glm::vec2, 2>
    {
        std::array<glm::vec2, 2> bounds{glm::vec2{1.0e9f}, glm::vec2{-1.0e9f}};
        for (const std::vector<Written_corner>& facet : facets) {
            for (const Written_corner& corner : facet) {
                bounds[0] = glm::min(bounds[0], corner.texcoord);
                bounds[1] = glm::max(bounds[1], corner.texcoord);
            }
        }
        return bounds;
    }

    GEO::Mesh                                mesh{3, true};
    std::vector<Kit_texture_kind>            kinds;
    std::vector<std::vector<Written_corner>> facets;
};

void expect_near(const glm::vec2& actual, const glm::vec2& expected, const float tolerance = 1.0e-4f)
{
    EXPECT_LT(glm::length(actual - expected), tolerance) << actual.x << " " << actual.y << " expected " << expected.x << " " << expected.y;
}

// Every facet has coordinates on every corner, with the handedness of map_planar() (T3, T4): dP/du x dP/dv against the
// facet's normal, and no zero area in texture space.
void expect_mapped_unmirrored(const Written_mesh& written)
{
    for (std::size_t f = 0; f < written.facets.size(); ++f) {
        const std::vector<Written_corner>& corners = written.facets[f];
        for (const Written_corner& corner : corners) {
            ASSERT_TRUE(corner.has_texcoord) << "facet " << f;
        }
        const glm::vec3 e1 = corners[1].position - corners[0].position;
        const glm::vec3 e2 = corners[2].position - corners[0].position;
        const glm::vec2 d1 = corners[1].texcoord - corners[0].texcoord;
        const glm::vec2 d2 = corners[2].texcoord - corners[0].texcoord;
        const float     det = (d1.x * d2.y) - (d2.x * d1.y);
        ASSERT_GT(std::abs(det), 1.0e-9f) << "facet " << f << " has no area in texture space";
        const glm::vec3 tangent   = ((e1 * d2.y) - (e2 * d1.y)) / det;
        const glm::vec3 bitangent = ((e2 * d1.x) - (e1 * d2.x)) / det;
        EXPECT_LT(glm::dot(glm::cross(tangent, bitangent), glm::cross(e1, e2)), 0.0f) << "facet " << f << " is mirrored";
    }
}

// Two rings of four points around +Y, counter-clockwise seen from above, at y 0 and 1, and a third at y 2.
auto make_square_rings(const int ring_count) -> std::vector<glm::vec3>
{
    std::vector<glm::vec3> points;
    for (int r = 0; r < ring_count; ++r) {
        const float y = static_cast<float>(r);
        points.push_back(glm::vec3{ 0.5f, y,  0.5f});
        points.push_back(glm::vec3{ 0.5f, y, -0.5f});
        points.push_back(glm::vec3{-0.5f, y, -0.5f});
        points.push_back(glm::vec3{-0.5f, y,  0.5f});
    }
    return points;
}

TEST(Kit_blocks, frames_place_points)
{
    const Kit_frame turned = make_kit_frame_turned(glm::vec3{1.0f, 0.0f, 0.0f}, glm::vec3{0.0f, 0.0f, -1.0f});
    expect_near(glm::vec2{turned.at(glm::vec3{1.0f, 0.0f, 0.0f}).x, turned.at(glm::vec3{1.0f, 0.0f, 0.0f}).z}, glm::vec2{1.0f, -1.0f});
    const Kit_frame leaning = make_kit_frame_leaning(glm::vec3{0.0f}, glm::vec2{0.5f, 0.0f});
    EXPECT_FLOAT_EQ(leaning.at(glm::vec3{0.0f, 2.0f, 0.0f}).x, 1.0f);
    const Kit_frame sloping = make_kit_frame_sloping(glm::vec3{0.0f}, 0.5f);
    EXPECT_FLOAT_EQ(sloping.at(glm::vec3{0.0f, 0.0f, 2.0f}).y, 1.0f);
    const Kit_frame rising = make_kit_frame_rising(glm::vec3{0.0f}, 0.25f);
    EXPECT_FLOAT_EQ(rising.at(glm::vec3{4.0f, 0.0f, 0.0f}).y, 1.0f);
    // A level direction: x straight down, so a lying lathe has a ring point or side facing down.
    const Kit_frame along = make_kit_frame_along(glm::vec3{0.0f}, glm::vec3{1.0f, 0.0f, 0.0f});
    EXPECT_EQ(along.x, glm::vec3(0.0f, -1.0f, 0.0f));
    EXPECT_EQ(along.y, glm::vec3(1.0f, 0.0f, 0.0f));
    EXPECT_NEAR(glm::dot(glm::cross(along.x, along.y), along.z), 1.0f, 1.0e-6f);
    const Kit_frame tilted = make_kit_frame_along(glm::vec3{0.0f}, glm::normalize(glm::vec3{1.0f, 1.0f, 0.0f}));
    EXPECT_NEAR(glm::dot(tilted.x, tilted.y), 0.0f, 1.0e-6f);
    EXPECT_LT(tilted.x.y, 0.0f);
}

TEST(Kit_blocks, around_length_is_whole_tiles_from_two_tiles)
{
    EXPECT_FLOAT_EQ(get_kit_around_length(1.3f), 1.3f);
    EXPECT_FLOAT_EQ(get_kit_around_length(1.99f), 1.99f);
    EXPECT_FLOAT_EQ(get_kit_around_length(2.4f), 2.0f);
    EXPECT_FLOAT_EQ(get_kit_around_length(2.6f), 3.0f);
}

TEST(Kit_blocks, loft_facet_counts_per_end)
{
    const std::vector<glm::vec3> points = make_square_rings(3);
    class Case
    {
    public:
        Kit_loft_end first;
        Kit_loft_end last;
        std::size_t  facets;
        std::size_t  vertices;
    };
    const std::array<Case, 5> cases{{
        {Kit_loft_end::polygon, Kit_loft_end::polygon, 10, 12},
        {Kit_loft_end::fan,     Kit_loft_end::fan,     16, 14},
        {Kit_loft_end::paired,  Kit_loft_end::paired,  10, 12},
        {Kit_loft_end::open,    Kit_loft_end::polygon,  9, 12},
        {Kit_loft_end::loop,    Kit_loft_end::loop,    12, 12}
    }};
    for (const Case& c : cases) {
        Kit_mesh_builder builder;
        const uint32_t first = add_loft(builder, Kit_loft{
            .points = points, .point_count = 4, .first_end = c.first, .last_end = c.last,
            .first_point = glm::vec3{0.0f, -1.0f, 0.0f}, .last_point = glm::vec3{0.0f, 3.0f, 0.0f}
        });
        EXPECT_EQ(first, 0u);
        EXPECT_EQ(builder.get_facet_count(), c.facets);
        EXPECT_EQ(builder.get_positions().size(), c.vertices);
        const Written_mesh written{builder};
        expect_mapped_unmirrored(written);
    }
    {
        // A concave end closed by convex pieces at both ends.
        Kit_mesh_builder builder;
        const std::array<std::vector<uint32_t>, 2> pieces{{{0, 1, 2}, {0, 2, 3}}};
        add_loft(builder, Kit_loft{.points = points, .point_count = 4, .cap_pieces = pieces});
        EXPECT_EQ(builder.get_facet_count(), 12u);
        expect_mapped_unmirrored(Written_mesh{builder});
    }
}

TEST(Kit_blocks, loft_facet_counts_per_cell)
{
    const std::vector<glm::vec3> points = make_square_rings(3);
    for (const Kit_loft_cell cell : {Kit_loft_cell::diagonal_a, Kit_loft_cell::diagonal_b, Kit_loft_cell::alternating, Kit_loft_cell::mirrored}) {
        Kit_mesh_builder builder;
        add_loft(builder, Kit_loft{.points = points, .point_count = 4, .cell = cell, .mirror_run = 2});
        EXPECT_EQ(builder.get_facet_count(), 18u);
        const Written_mesh written{builder};
        EXPECT_EQ(written.get_triangle_count(), 20u);
        expect_mapped_unmirrored(written);
    }
    {
        // Per cell: a quad, then triangles; per cell slots.
        std::array<Kit_loft_cell, 8> cells{};
        std::array<uint32_t, 8>      slots{};
        for (std::size_t i = 0; i < cells.size(); ++i) {
            cells[i] = ((i % 2) == 0) ? Kit_loft_cell::quad : Kit_loft_cell::diagonal_b;
            slots[i] = static_cast<uint32_t>(i % 3);
        }
        Kit_mesh_builder builder;
        builder.set_slot(7);
        add_loft(builder, Kit_loft{.points = points, .point_count = 4, .cells = cells, .cell_slots = slots});
        EXPECT_EQ(builder.get_facet_count(), 4u + 8u + 2u);
        EXPECT_EQ(builder.get_slot(), 7u); // restored
        Written_mesh written{builder};
        std::vector<uint32_t> facet_slots;
        read_kit_facet_slots(written.mesh, facet_slots);
        EXPECT_EQ(facet_slots[0], 0u);
        EXPECT_EQ(facet_slots[1], 1u); // the second cell's first triangle
        EXPECT_EQ(facet_slots.back(), 7u); // the ends take the band's slot, the builder's
    }
}

// mirrored: diagonal_b in the first half of a side of mirror_run points, diagonal_a in the second, so a side's halves
// are mirror images (the stone lantern's cap).
TEST(Kit_blocks, mirrored_cells_flip_at_the_middle_of_a_side)
{
    const std::vector<glm::vec3> points = make_square_rings(2);
    Kit_mesh_builder builder;
    add_loft(builder, Kit_loft{.points = points, .point_count = 4, .first_end = Kit_loft_end::open, .last_end = Kit_loft_end::open, .cell = Kit_loft_cell::mirrored, .mirror_run = 4});
    const Written_mesh written{builder};
    ASSERT_EQ(written.facets.size(), 8u);
    const auto vertices_of = [&written](const std::size_t f) -> std::vector<uint32_t> {
        std::vector<uint32_t> result;
        for (const Written_corner& corner : written.facets[f]) {
            result.push_back(corner.vertex);
        }
        return result;
    };
    EXPECT_EQ(vertices_of(0), (std::vector<uint32_t>{0, 1, 4})); // cell 0: diagonal_b
    EXPECT_EQ(vertices_of(2), (std::vector<uint32_t>{1, 2, 5})); // cell 1: diagonal_b
    EXPECT_EQ(vertices_of(4), (std::vector<uint32_t>{2, 3, 7})); // cell 2: diagonal_a
    EXPECT_EQ(vertices_of(6), (std::vector<uint32_t>{3, 0, 4})); // cell 3: diagonal_a
    expect_mapped_unmirrored(written);
}

// The seam point of a loft's rings: nearest the back on a standing loft, nearest down on a lying one, in the first ring.
TEST(Kit_blocks, loft_seam_point_by_the_one_rule)
{
    // Standing: points 1 and 2 lie at -Z; the first of equals wins.
    EXPECT_EQ(get_kit_loft_texture_seam_point(make_square_rings(2), 4), 1u);
    // Lying along +X: a ring of four points about the axis at y = 1, point 2 straight down.
    std::vector<glm::vec3> lying;
    for (const float x : {0.0f, 2.0f}) {
        lying.push_back(glm::vec3{x, 2.0f, 0.0f});
        lying.push_back(glm::vec3{x, 1.0f, -1.0f});
        lying.push_back(glm::vec3{x, 0.0f, 0.0f});
        lying.push_back(glm::vec3{x, 1.0f, 1.0f});
    }
    EXPECT_EQ(get_kit_loft_texture_seam_point(lying, 4), 2u);
    // One ring: the axis is the ring's normal (+Y), so it stands.
    EXPECT_EQ(get_kit_loft_texture_seam_point(std::span<const glm::vec3>{make_square_rings(1)}, 4), 1u);
}

TEST(Kit_blocks, open_wrap_is_a_grid_without_a_period)
{
    // Rows of three points along X, one metre apart, two rows one metre apart along -Z: a level grid facing up.
    const std::array<glm::vec3, 6> points{{
        {0.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f}, {2.0f, 0.0f, 0.0f},
        {0.0f, 0.0f, -1.0f}, {1.0f, 0.0f, -1.0f}, {2.0f, 0.0f, -1.0f}
    }};
    Kit_mesh_builder builder;
    add_loft(builder, Kit_loft{
        .points = points, .point_count = 3, .wrap = Kit_loft_wrap::open, .first_end = Kit_loft_end::open, .last_end = Kit_loft_end::open,
        .around_length = 7.3f
    });
    EXPECT_EQ(builder.get_facet_count(), 2u);
    const Written_mesh written{builder};
    expect_mapped_unmirrored(written);
    // s along the row at the given length (no rounding on an open loft), t from the last row.
    expect_near(written.facets[0][0].texcoord, glm::vec2{0.0f, 1.0f});
    expect_near(written.facets[1][1].texcoord, glm::vec2{7.3f, 1.0f});
    expect_near(written.facets[1][2].texcoord, glm::vec2{7.3f, 0.0f});
}

TEST(Kit_blocks, closed_wrap_seam_point_and_whole_tiles)
{
    // A square tube 1 m around a ring, then 2.6 m: the first keeps its length, the second takes three tiles.
    for (const float scale : {0.2f, 0.65f}) {
        std::vector<glm::vec3> points = make_square_rings(2);
        for (glm::vec3& p : points) {
            p.x *= 2.0f * scale;
            p.z *= 2.0f * scale;
        }
        Kit_mesh_builder builder;
        add_loft(builder, Kit_loft{.points = points, .point_count = 4, .seam_point = 2});
        const Written_mesh written{builder};
        expect_mapped_unmirrored(written);
        const float around   = 4.0f * 2.0f * scale;
        const float expected = (around < 2.0f) ? around : std::round(around);
        // The seam point: s 0 on the cells after it, the whole length on the cell before it.
        float lowest  = 1.0e9f;
        float highest = -1.0e9f;
        for (std::size_t f = 0; f < 4; ++f) {
            for (const Written_corner& corner : written.facets[f]) {
                if (corner.vertex == 2) {
                    lowest  = std::min(lowest, corner.texcoord.x);
                    highest = std::max(highest, corner.texcoord.x);
                }
            }
        }
        EXPECT_NEAR(lowest, 0.0f, 1.0e-5f);
        EXPECT_NEAR(highest, expected, 1.0e-5f);
        // Every band corner lies within [0, length] around, t from 1 at the first ring to 0 at the last.
        for (std::size_t f = 0; f < 4; ++f) {
            for (const Written_corner& corner : written.facets[f]) {
                EXPECT_GE(corner.texcoord.x, -1.0e-5f);
                EXPECT_LE(corner.texcoord.x, expected + 1.0e-5f);
                EXPECT_NEAR(corner.texcoord.y, 1.0f - corner.position.y, 1.0e-5f);
            }
        }
    }
}

TEST(Kit_blocks, along_map_runs_s_along_the_rings)
{
    // A square section 0.4 m wide along +X from x = 0 to x = 3; points counter-clockwise seen from +X.
    std::vector<glm::vec3> points;
    for (const float x : {0.0f, 3.0f}) {
        points.push_back(glm::vec3{x, -0.2f, -0.2f});
        points.push_back(glm::vec3{x,  0.2f, -0.2f});
        points.push_back(glm::vec3{x,  0.2f,  0.2f});
        points.push_back(glm::vec3{x, -0.2f,  0.2f});
    }
    Kit_mesh_builder builder;
    add_loft(builder, Kit_loft{.points = points, .point_count = 4, .map = Kit_loft_map::along});
    const Written_mesh written{builder};
    expect_mapped_unmirrored(written);
    for (std::size_t f = 0; f < 4; ++f) {
        for (const Written_corner& corner : written.facets[f]) {
            EXPECT_NEAR(corner.texcoord.x, corner.position.x, 1.0e-5f);
            EXPECT_GE(corner.texcoord.y, -1.0e-5f);
            EXPECT_LE(corner.texcoord.y, 1.6f + 1.0e-5f); // the true length around, not rounded
        }
    }
    // The end at +X maps by T4 from the piece's frame: u toward -Z, v down.
    for (const Written_corner& corner : written.facets[5]) {
        expect_near(corner.texcoord, glm::vec2{-corner.position.z, -corner.position.y});
    }
}

TEST(Kit_blocks, fitted_map_takes_the_given_shares)
{
    const std::vector<glm::vec3> points = make_square_rings(2);
    const std::array<float, 4> point_s{0.0f, 0.25f, 0.5f, 0.75f};
    const std::array<float, 2> ring_t{1.0f, 0.5f};
    const std::array<float, 2> end_t{1.0f, 0.0f}; // the fan's point at the image's end
    Kit_mesh_builder builder;
    add_loft(builder, Kit_loft{
        .points = points, .point_count = 4, .wrap = Kit_loft_wrap::open, .first_end = Kit_loft_end::open, .last_end = Kit_loft_end::fan,
        .last_point = glm::vec3{0.0f, 2.0f, 0.0f}, .map = Kit_loft_map::fitted, .point_s = point_s, .ring_t = ring_t, .end_t = end_t
    });
    const Written_mesh written{builder};
    expect_mapped_unmirrored(written);
    for (const Kit_texture_kind kind : written.kinds) {
        EXPECT_EQ(kind, Kit_texture_kind::fitted);
    }
    expect_near(written.facets[0][0].texcoord, glm::vec2{0.0f, 1.0f});
    expect_near(written.facets[2][1].texcoord, glm::vec2{0.75f, 1.0f}); // the last cell's second point
    expect_near(written.facets.back()[2].texcoord, glm::vec2{0.625f, 0.0f}); // the fan's point: v at end_t, u mid cell
}

TEST(Kit_blocks, fitted_map_folds_across_a_closed_loft)
{
    // Rings of three points folded across the width: 0, 1, then 0.5 on the underside.
    const std::vector<glm::vec3> points = {
        {1.0f, 0.0f, 0.0f}, {-1.0f, 0.0f, 0.0f}, {0.0f, -0.5f, 0.0f},
        {1.0f, 0.0f, 1.0f}, {-1.0f, 0.0f, 1.0f}, {0.0f, -0.5f, 1.0f}
    };
    const std::array<float, 3> point_s{0.0f, 1.0f, 0.5f};
    const std::array<float, 2> ring_t{1.0f, 0.0f};
    Kit_mesh_builder builder;
    add_loft(builder, Kit_loft{
        .points = points, .point_count = 3, .first_end = Kit_loft_end::open, .last_end = Kit_loft_end::open,
        .map = Kit_loft_map::fitted, .point_s = point_s, .ring_t = ring_t
    });
    const Written_mesh written{builder};
    ASSERT_EQ(written.facets.size(), 3u);
    expect_mapped_unmirrored(written);
    // The cells whose shares fall are the back, read as 1 - share: 0 at the second point, 1 at the first.
    expect_near(written.facets[1][0].texcoord, glm::vec2{0.0f, 1.0f});
    expect_near(written.facets[1][1].texcoord, glm::vec2{0.5f, 1.0f});
    expect_near(written.facets[2][0].texcoord, glm::vec2{0.5f, 1.0f});
    expect_near(written.facets[2][1].texcoord, glm::vec2{1.0f, 1.0f});
}

TEST(Kit_blocks, flat_bands_and_polygon_caps_map_upright)
{
    // A washer: rings of the ring profile on a loop; its top and bottom bands are flat (Q8).
    const std::array<Kit_lathe_ring, 4> profile = make_kit_ring_profile(0.5f, 1.0f, 0.0f, 0.2f);
    Kit_mesh_builder builder;
    add_lathe(builder, Kit_frame{}, Kit_lathe{.rings = profile, .segments = 8, .bottom = Kit_lathe_cap::loop});
    EXPECT_EQ(builder.get_facet_count(), 32u);
    const Written_mesh written{builder};
    expect_mapped_unmirrored(written);
    // Band 1, from the outer top ring to the inner top ring: facing up, u along X, v along Z.
    for (std::size_t f = 8; f < 16; ++f) {
        for (const Written_corner& corner : written.facets[f]) {
            expect_near(corner.texcoord, glm::vec2{corner.position.x, corner.position.z});
        }
    }
    // A prism's top cap: the same upright map.
    Kit_mesh_builder prism_builder;
    add_prism(prism_builder, Kit_frame{}, 6, 0.5f, 0.0f, 1.0f);
    const Written_mesh prism{prism_builder};
    expect_mapped_unmirrored(prism);
    for (const Written_corner& corner : prism.facets[7]) {
        expect_near(corner.texcoord, glm::vec2{corner.position.x, corner.position.z});
    }
}

TEST(Kit_blocks, lathe_maps_around_with_its_seam_at_the_back)
{
    // A cylinder 3 m around and 2 m high with a cone on top: whole tiles at every segment count.
    const float radius = 3.0f / (2.0f * pi);
    std::array<std::array<glm::vec2, 2>, 2> bounds{};
    for (const int segments : {8, 16}) {
        const std::array<Kit_lathe_ring, 2> rings{{{radius, 0.0f}, {radius, 2.0f}}};
        Kit_mesh_builder builder;
        add_lathe(builder, Kit_frame{}, Kit_lathe{.rings = rings, .segments = segments, .top = Kit_lathe_cap::point, .top_y = 3.0f});
        const Written_mesh written{builder};
        expect_mapped_unmirrored(written);
        // The seam point is the ring point at -Z: point n / 4 from +X toward -Z.
        const uint32_t seam = static_cast<uint32_t>(segments / 4);
        float lowest = 1.0e9f;
        for (const glm::vec2& t : written.get_vertex_texcoords(seam, static_cast<std::size_t>(segments))) {
            lowest = std::min(lowest, t.x);
        }
        EXPECT_NEAR(lowest, 0.0f, 1.0e-5f);
        // The cone's point: below t = 0 by the slant height, s in the middle of its base edge.
        const std::size_t fan_facet = static_cast<std::size_t>(segments) + 1; // after the bands and the bottom polygon
        const std::vector<Written_corner>& fan = written.facets[fan_facet];
        EXPECT_NEAR(fan[2].texcoord.y, -std::sqrt((radius * radius) + 1.0f), 1.0e-4f);
        EXPECT_NEAR(fan[2].texcoord.x, 0.5f * (fan[0].texcoord.x + fan[1].texcoord.x), 1.0e-5f);
        // Band corners: t is the distance below the top ring.
        for (std::size_t f = 0; f < static_cast<std::size_t>(segments); ++f) {
            for (const Written_corner& corner : written.facets[f]) {
                EXPECT_NEAR(corner.texcoord.y, 2.0f - corner.position.y, 1.0e-5f);
            }
        }
        std::array<glm::vec2, 2> band_bounds{glm::vec2{1.0e9f}, glm::vec2{-1.0e9f}};
        for (std::size_t f = 0; f < static_cast<std::size_t>(segments); ++f) {
            for (const Written_corner& corner : written.facets[f]) {
                band_bounds[0] = glm::min(band_bounds[0], corner.texcoord);
                band_bounds[1] = glm::max(band_bounds[1], corner.texcoord);
            }
        }
        bounds[(segments == 8) ? 0 : 1] = band_bounds;
    }
    // T9: the same tile count and bounds at both segment counts.
    expect_near(bounds[0][0], bounds[1][0]);
    expect_near(bounds[0][1], bounds[1][1]);
    expect_near(bounds[0][1], glm::vec2{3.0f, 2.0f});
}

TEST(Kit_blocks, lying_lathe_has_its_seam_underneath)
{
    const std::array<Kit_lathe_ring, 2> rings{{{0.3f, 0.0f}, {0.3f, 1.0f}}};
    Kit_mesh_builder builder;
    const Kit_frame frame = make_kit_frame_along(glm::vec3{0.0f, 1.0f, 0.0f}, glm::vec3{1.0f, 0.0f, 0.0f});
    add_lathe(builder, frame, Kit_lathe{.rings = rings, .segments = 8});
    const Written_mesh written{builder};
    expect_mapped_unmirrored(written);
    // Point 0 lies on the frame's x, straight down.
    EXPECT_NEAR(builder.get_positions()[0].y, 0.7f, 1.0e-6f);
    float lowest = 1.0e9f;
    for (const glm::vec2& t : written.get_vertex_texcoords(0, 8)) {
        lowest = std::min(lowest, t.x);
    }
    EXPECT_NEAR(lowest, 0.0f, 1.0e-5f);
}

TEST(Kit_blocks, lying_lathe_caps_take_world_up)
{
    const std::array<Kit_lathe_ring, 2> rings{{{0.3f, 0.0f}, {0.3f, 1.0f}}};
    Kit_mesh_builder builder;
    const Kit_frame frame = make_kit_frame_along(glm::vec3{0.0f, 1.0f, 0.0f}, glm::vec3{1.0f, 0.0f, 0.0f});
    add_lathe(builder, frame, Kit_lathe{.rings = rings, .segments = 8});
    const Written_mesh written{builder};
    expect_mapped_unmirrored(written);
    // The cap at +X (after the 8 bands and the cap at the origin): u toward -Z, v down from the axis.
    for (const Written_corner& corner : written.facets[9]) {
        EXPECT_NEAR(corner.position.x, 1.0f, 1.0e-6f);
        expect_near(corner.texcoord, glm::vec2{-corner.position.z, 1.0f - corner.position.y});
    }
}

TEST(Kit_blocks, flat_end_ring_is_hard_where_it_would_shade_smooth)
{
    const auto get_cap_normal = [](const std::span<const Kit_lathe_ring> rings) -> std::optional<glm::vec3> {
        Kit_mesh_builder builder{50.0f};
        add_lathe(builder, Kit_frame{}, Kit_lathe{.rings = rings, .segments = 16});
        GEO::Mesh mesh{3, true};
        builder.write(mesh);
        GEO::AttributesManager& attributes = mesh.facet_corners.attributes();
        if (!attributes.is_defined(erhe::geometry::Attribute_descriptors::s_normal.present_name)) {
            return std::nullopt;
        }
        erhe::geometry::Attribute_present<GEO::vec3f> normal{attributes, erhe::geometry::Attribute_descriptors::s_normal};
        const GEO::index_t top_cap = mesh.facets.nb() - 1;
        const GEO::index_t corner  = mesh.facets.corner(top_cap, 0);
        if (!normal.has(corner)) {
            return std::nullopt;
        }
        const GEO::vec3f n = normal.get(corner);
        return glm::vec3{n.x, n.y, n.z};
    };
    // A top that meets a gentle slope within the crease angle: its ring is hard, so the cap keeps its own normal.
    const std::array<Kit_lathe_ring, 3> gentle{{{1.0f, 0.0f}, {1.0f, 0.5f}, {0.9f, 0.55f}}};
    const std::optional<glm::vec3> gentle_normal = get_cap_normal(gentle);
    ASSERT_TRUE(gentle_normal.has_value());
    EXPECT_LT(glm::length(gentle_normal.value() - glm::vec3{0.0f, 1.0f, 0.0f}), 1.0e-5f);
    // A cylinder's top meets its side at a right angle: the crease angle splits it, and no ring is named.
    const std::array<Kit_lathe_ring, 2> cylinder{{{1.0f, 0.0f}, {1.0f, 1.0f}}};
    EXPECT_FALSE(get_cap_normal(cylinder).has_value());
}

TEST(Kit_blocks, lathe_keeps_band_and_end_slots_and_restores_the_slot)
{
    const std::array<Kit_lathe_ring, 3> rings{{{0.5f, 0.0f}, {0.5f, 1.0f}, {0.4f, 1.2f}}};
    const std::array<uint32_t, 2> band_slots{3, 4};
    Kit_mesh_builder builder;
    builder.set_slot(9);
    add_lathe(builder, Kit_frame{}, Kit_lathe{.rings = rings, .segments = 6, .top = Kit_lathe_cap::point, .top_y = 1.5f, .band_slots = band_slots});
    EXPECT_EQ(builder.get_slot(), 9u);
    Written_mesh written{builder};
    std::vector<uint32_t> slots;
    read_kit_facet_slots(written.mesh, slots);
    EXPECT_EQ(slots[0], 3u);
    EXPECT_EQ(slots[6], 4u);
    EXPECT_EQ(slots[12], 3u); // the bottom polygon takes the first band's
    EXPECT_EQ(slots.back(), 4u); // the point cap the last band's
}

TEST(Kit_blocks, box_maps_upright_by_t4)
{
    Kit_mesh_builder builder;
    builder.add_box(glm::vec3{-1.0f, 0.0f, -0.5f}, glm::vec3{1.0f, 2.0f, 0.5f});
    const Written_mesh written{builder};
    expect_mapped_unmirrored(written);
    // +z face: u along X, v down; +x face: u toward -Z.
    for (const Written_corner& corner : written.facets[2]) {
        expect_near(corner.texcoord, glm::vec2{corner.position.x, -corner.position.y});
    }
    for (const Written_corner& corner : written.facets[0]) {
        expect_near(corner.texcoord, glm::vec2{-corner.position.z, -corner.position.y});
    }
}

TEST(Kit_blocks, box_maps_along_an_axis)
{
    // A post 3 m tall mapped along Y: its four sides run s up the post, its ends map upright.
    Kit_mesh_builder builder;
    builder.add_box(Kit_frame{}, glm::vec3{-0.1f, 0.0f, -0.1f}, glm::vec3{0.1f, 3.0f, 0.1f}, make_kit_box_map_along(Kit_axis::y));
    const Written_mesh written{builder};
    expect_mapped_unmirrored(written);
    for (const std::size_t f : {std::size_t{0}, std::size_t{2}, std::size_t{3}, std::size_t{5}}) {
        for (const Written_corner& corner : written.facets[f]) {
            EXPECT_NEAR(corner.texcoord.x, corner.position.y, 1.0e-5f);
        }
    }
    for (const Written_corner& corner : written.facets[1]) {
        expect_near(corner.texcoord, glm::vec2{corner.position.x, corner.position.z});
    }
    // add_beam() maps along its length from a.
    Kit_mesh_builder beam_builder;
    beam_builder.add_beam(glm::vec3{1.0f, 1.0f, 0.0f}, glm::vec3{1.0f, 1.0f, -4.0f}, 0.2f, 0.3f);
    const Written_mesh beam{beam_builder};
    expect_mapped_unmirrored(beam);
    for (const Written_corner& corner : beam.facets[1]) {
        EXPECT_NEAR(corner.texcoord.x, -corner.position.z, 1.0e-5f);
    }
}

TEST(Kit_blocks, box_map_longest_follows_the_ratio)
{
    // A box 4 m along X and 0.5 m across: a long member at the ratio 4, upright at the ratio 10.
    const glm::vec3 hi{4.0f, 0.5f, 0.5f};
    Kit_mesh_builder upright_builder;
    upright_builder.add_box(Kit_frame{}, glm::vec3{0.0f}, hi, Kit_box_map{.mode = Kit_box_map_mode::longest, .longest_ratio = 10.0f});
    Kit_mesh_builder along_builder;
    along_builder.add_box(Kit_frame{}, glm::vec3{0.0f}, hi, Kit_box_map{.mode = Kit_box_map_mode::longest, .longest_ratio = 4.0f});
    Kit_mesh_builder reference_builder;
    reference_builder.add_box(Kit_frame{}, glm::vec3{0.0f}, hi, make_kit_box_map_along(Kit_axis::x));
    const Written_mesh upright{upright_builder};
    const Written_mesh along{along_builder};
    const Written_mesh reference{reference_builder};
    expect_mapped_unmirrored(upright);
    expect_mapped_unmirrored(along);
    for (std::size_t f = 0; f < 6; ++f) {
        for (std::size_t c = 0; c < 4; ++c) {
            expect_near(along.facets[f][c].texcoord, reference.facets[f][c].texcoord);
        }
    }
    // The -z face: upright its u runs toward -X, along X it runs toward +X.
    for (std::size_t c = 0; c < 4; ++c) {
        EXPECT_NEAR(upright.facets[5][c].texcoord.x, -upright.facets[5][c].position.x, 1.0e-5f);
        EXPECT_NEAR(along.facets[5][c].texcoord.x, along.facets[5][c].position.x, 1.0e-5f);
    }
}

TEST(Kit_blocks, box_map_frame_offset_turns_and_fitted)
{
    // A texture frame apart from the box's: a box 2 m to the right continues the first one's map.
    const Kit_texture_frame shared{.origin = glm::vec3{0.0f}};
    Kit_mesh_builder builder;
    builder.add_box(Kit_frame{.origin = glm::vec3{2.0f, 0.0f, 0.0f}}, glm::vec3{0.0f}, glm::vec3{1.0f}, Kit_box_map{.texture_frame = shared});
    const Written_mesh written{builder};
    for (const Written_corner& corner : written.facets[2]) {
        expect_near(corner.texcoord, glm::vec2{corner.position.x, -corner.position.y});
    }
    // Without it the box's own origin starts the map.
    Kit_mesh_builder own_builder;
    own_builder.add_box(Kit_frame{.origin = glm::vec3{2.0f, 0.0f, 0.0f}}, glm::vec3{0.0f}, glm::vec3{1.0f});
    const Written_mesh own{own_builder};
    for (const Written_corner& corner : own.facets[2]) {
        expect_near(corner.texcoord, glm::vec2{corner.position.x - 2.0f, -corner.position.y});
    }
    // An offset after a quarter turn: (u, v) -> (-v, u) + offset.
    Kit_mesh_builder turned_builder;
    turned_builder.add_box(Kit_frame{}, glm::vec3{0.0f}, glm::vec3{1.0f}, Kit_box_map{.offset = glm::vec2{0.5f, 0.25f}, .quarter_turns = 1});
    const Written_mesh turned{turned_builder};
    expect_mapped_unmirrored(turned);
    for (const Written_corner& corner : turned.facets[2]) {
        expect_near(corner.texcoord, glm::vec2{corner.position.y + 0.5f, corner.position.x + 0.25f});
    }
    // Fitted: one image per face, 0 to 1.
    Kit_mesh_builder fitted_builder;
    fitted_builder.add_box(Kit_frame{}, glm::vec3{0.0f}, glm::vec3{3.0f, 2.0f, 1.0f}, Kit_box_map{.mode = Kit_box_map_mode::fitted});
    const Written_mesh fitted{fitted_builder};
    expect_mapped_unmirrored(fitted);
    for (const Kit_texture_kind kind : fitted.kinds) {
        EXPECT_EQ(kind, Kit_texture_kind::fitted);
    }
    const std::array<glm::vec2, 2> bounds = fitted.get_bounds();
    expect_near(bounds[0], glm::vec2{0.0f});
    expect_near(bounds[1], glm::vec2{1.0f});
}

TEST(Kit_blocks, sheared_box_carries_its_map)
{
    // A leaning leg: its front face maps by T4 from the leaning frame, so the map leans with it.
    const Kit_frame leaning = make_kit_frame_leaning(glm::vec3{0.0f}, glm::vec2{0.3f, 0.0f});
    Kit_mesh_builder builder;
    builder.add_box(leaning, glm::vec3{-0.1f, 0.0f, -0.1f}, glm::vec3{0.1f, 1.0f, 0.1f});
    const Written_mesh written{builder};
    expect_mapped_unmirrored(written);
}

// A square 0.6 m wide at y = 1, counter-clockwise seen from above.
auto make_square_top() -> std::array<glm::vec3, 4>
{
    return std::array<glm::vec3, 4>{{{0.3f, 1.0f, 0.3f}, {0.3f, 1.0f, -0.3f}, {-0.3f, 1.0f, -0.3f}, {-0.3f, 1.0f, 0.3f}}};
}

TEST(Kit_blocks, extrusion_facet_counts_per_option)
{
    const std::array<glm::vec3, 4> top = make_square_top();
    {
        // A depth: the back ring first, then the outline; four sides and two caps.
        Kit_mesh_builder builder;
        builder.add_vertex(glm::vec3{9.0f});
        builder.set_slot(5);
        const uint32_t first = add_extrusion(builder, Kit_extrusion{.outline = top, .depth = glm::vec3{0.0f, -1.0f, 0.0f}});
        EXPECT_EQ(first, 1u);
        EXPECT_EQ(builder.get_facet_count(), 6u);
        EXPECT_EQ(builder.get_positions().size(), 9u);
        EXPECT_EQ(builder.get_positions()[first], glm::vec3(0.3f, 0.0f, 0.3f));
        EXPECT_EQ(builder.get_positions()[first + 4], top[0]);
        EXPECT_EQ(builder.get_slot(), 5u);
        expect_mapped_unmirrored(Written_mesh{builder});
    }
    {
        // Back points as given: a sloped top over a level bottom; end slots back, front.
        std::array<glm::vec3, 4> bottom = make_square_top();
        for (glm::vec3& p : bottom) {
            p.y = -0.5f * p.x;
        }
        const std::array<uint32_t, 2> end_slots{2, 3};
        Kit_mesh_builder builder;
        add_extrusion(builder, Kit_extrusion{.outline = top, .back = bottom, .end_slots = end_slots});
        EXPECT_EQ(builder.get_facet_count(), 6u);
        EXPECT_EQ(builder.get_positions()[0], bottom[0]);
        const Written_mesh written{builder};
        expect_mapped_unmirrored(written);
        std::vector<uint32_t> slots;
        read_kit_facet_slots(written.mesh, slots);
        EXPECT_EQ(slots[4], 2u);
        EXPECT_EQ(slots[5], 3u);
    }
    {
        // An apex behind the front: a pyramid of four triangles on its base polygon, facing out.
        Kit_mesh_builder builder;
        const uint32_t first = add_extrusion(builder, Kit_extrusion{.outline = top, .apex = glm::vec3{0.0f, 0.0f, 0.0f}});
        EXPECT_EQ(builder.get_facet_count(), 5u);
        EXPECT_EQ(builder.get_positions().size(), 5u);
        EXPECT_EQ(builder.get_positions()[first], top[0]);
        const Written_mesh written{builder};
        expect_mapped_unmirrored(written);
        // T7: each apex corner takes the middle s of its base edge.
        const std::vector<Written_corner>& fan = written.facets[0];
        EXPECT_NEAR(fan[0].texcoord.x, 0.5f * (fan[1].texcoord.x + fan[2].texcoord.x), 1.0e-5f);
        const glm::vec3 normal = glm::cross(fan[1].position - fan[0].position, fan[2].position - fan[0].position);
        EXPECT_GT(glm::dot(normal, ((fan[0].position + fan[1].position + fan[2].position) / 3.0f) - glm::vec3{0.0f, 0.5f, 0.0f}), 0.0f);
    }
    {
        // A concave L outline closed by convex pieces at both ends: eight sides and three pieces a cap.
        const std::array<glm::vec3, 8> outline{{
            {1.0f, 0.0f, 0.0f}, {1.0f, 0.0f, -1.0f}, {1.0f, 0.5f, -1.0f}, {1.0f, 1.0f, -1.0f},
            {1.0f, 1.0f, 0.0f}, {1.0f, 1.0f, 1.0f}, {1.0f, 0.5f, 1.0f}, {1.0f, 0.5f, 0.0f}
        }};
        const std::array<std::vector<uint32_t>, 3> pieces{{{0, 1, 2, 7}, {7, 2, 3, 4}, {6, 7, 4, 5}}};
        Kit_mesh_builder builder;
        add_extrusion(builder, Kit_extrusion{.outline = outline, .depth = glm::vec3{-2.0f, 0.0f, 0.0f}, .cap_pieces = pieces, .map = Kit_extrusion_map::along});
        EXPECT_EQ(builder.get_facet_count(), 14u);
        EXPECT_EQ(builder.get_positions()[0].x, -1.0f);
        expect_mapped_unmirrored(Written_mesh{builder});
    }
}

TEST(Kit_blocks, extrusion_maps_around_and_along)
{
    {
        // Standing: s around from the first point, 2.4 m made two tiles; t down from the front; the top cap upright.
        const std::array<glm::vec3, 4> top = make_square_top();
        Kit_mesh_builder builder;
        add_extrusion(builder, Kit_extrusion{.outline = top, .depth = glm::vec3{0.0f, -1.0f, 0.0f}});
        const Written_mesh written{builder};
        float lowest  = 1.0e9f;
        float highest = -1.0e9f;
        for (std::size_t f = 0; f < 4; ++f) {
            for (const Written_corner& corner : written.facets[f]) {
                EXPECT_NEAR(corner.texcoord.y, 1.0f - corner.position.y, 1.0e-5f);
                if ((corner.vertex % 4) == 0) {
                    lowest  = std::min(lowest, corner.texcoord.x);
                    highest = std::max(highest, corner.texcoord.x);
                }
            }
        }
        EXPECT_NEAR(lowest, 0.0f, 1.0e-5f);
        EXPECT_NEAR(highest, 2.0f, 1.0e-5f);
        for (const Written_corner& corner : written.facets[5]) {
            expect_near(corner.texcoord, glm::vec2{corner.position.x, corner.position.z});
        }
    }
    {
        // Lying along X from x = 0 to x = 3: s from the back, t around at its true length.
        const std::array<glm::vec3, 4> outline{{{3.0f, -0.2f, -0.2f}, {3.0f, 0.2f, -0.2f}, {3.0f, 0.2f, 0.2f}, {3.0f, -0.2f, 0.2f}}};
        Kit_mesh_builder builder;
        add_extrusion(builder, Kit_extrusion{.outline = outline, .depth = glm::vec3{-3.0f, 0.0f, 0.0f}, .map = Kit_extrusion_map::along});
        const Written_mesh written{builder};
        expect_mapped_unmirrored(written);
        for (std::size_t f = 0; f < 4; ++f) {
            for (const Written_corner& corner : written.facets[f]) {
                EXPECT_NEAR(corner.texcoord.x, corner.position.x, 1.0e-5f);
                EXPECT_GE(corner.texcoord.y, -1.0e-5f);
                EXPECT_LE(corner.texcoord.y, 1.6f + 1.0e-5f);
            }
        }
    }
}

// Stations along +X at the x values, the path bent up by the bend at each; a square section 0.2 m wide.
auto make_rope_stations(const std::span<const float> xs, const float bend) -> std::vector<Kit_sweep_station>
{
    std::vector<Kit_sweep_station> stations;
    for (const float x : xs) {
        stations.push_back(Kit_sweep_station{.center = glm::vec3{x, bend * x * x, 0.0f}, .side = glm::vec3{0.0f, 0.0f, -0.1f}, .up = glm::vec3{0.0f, 0.1f, 0.0f}});
    }
    return stations;
}

const std::array<glm::vec2, 4> c_rope_section{{{0.0f, -1.0f}, {1.0f, 0.0f}, {0.0f, 1.0f}, {-1.0f, 0.0f}}};

TEST(Kit_blocks, sweep_facet_counts_and_along_map)
{
    const std::array<float, 4> xs{0.0f, 1.0f, 2.0f, 3.0f};
    const std::vector<Kit_sweep_station> stations = make_rope_stations(xs, 0.0f);
    {
        Kit_mesh_builder builder;
        const uint32_t first = add_sweep(builder, Kit_sweep{.stations = stations, .section = c_rope_section, .shading = Kit_loft_shading::smooth});
        EXPECT_EQ(first, 0u);
        EXPECT_EQ(builder.get_facet_count(), 14u);
        EXPECT_EQ(builder.get_positions()[0], glm::vec3(0.0f, -0.1f, 0.0f)); // the section's first point, down
        EXPECT_EQ(builder.get_positions()[1], glm::vec3(0.0f, 0.0f, -0.1f));
        const Written_mesh written{builder};
        expect_mapped_unmirrored(written);
        // s the arc length along the path, t around from the seam point underneath at the section's true length.
        for (std::size_t f = 0; f < 12; ++f) {
            for (const Written_corner& corner : written.facets[f]) {
                EXPECT_NEAR(corner.texcoord.x, corner.position.x, 1.0e-5f);
                EXPECT_GE(corner.texcoord.y, -1.0e-5f);
                EXPECT_LE(corner.texcoord.y, (4.0f * 0.1f * std::sqrt(2.0f)) + 1.0e-5f);
            }
        }
        for (const glm::vec2& t : written.get_vertex_texcoords(0, 4)) {
            EXPECT_NEAR(std::min(t.y, std::abs(t.y - (0.4f * std::sqrt(2.0f)))), 0.0f, 1.0e-5f);
        }
    }
    {
        // Closed: the last station joins the first, no ends; triangle cells.
        Kit_mesh_builder builder;
        add_sweep(builder, Kit_sweep{.stations = stations, .section = c_rope_section, .path = Kit_sweep_path::closed, .cell = Kit_loft_cell::diagonal_a});
        EXPECT_EQ(builder.get_facet_count(), 32u);
        expect_mapped_unmirrored(Written_mesh{builder});
    }
}

TEST(Kit_blocks, sweep_seam_and_t_bounds_hold_across_station_counts)
{
    // A bent rope at two station counts: the same seam point and the same t range.
    std::array<std::array<float, 2>, 2> t_range{};
    for (const int count : {4, 12}) {
        std::vector<float> xs;
        for (int i = 0; i <= count; ++i) {
            xs.push_back(2.0f * static_cast<float>(i) / static_cast<float>(count));
        }
        const std::vector<Kit_sweep_station> stations = make_rope_stations(xs, 0.2f);
        Kit_mesh_builder builder;
        add_sweep(builder, Kit_sweep{.stations = stations, .section = c_rope_section});
        const Written_mesh written{builder};
        expect_mapped_unmirrored(written);
        float low  = 1.0e9f;
        float high = -1.0e9f;
        for (std::size_t f = 0, end = static_cast<std::size_t>(count) * 4; f < end; ++f) {
            for (const Written_corner& corner : written.facets[f]) {
                low  = std::min(low, corner.texcoord.y);
                high = std::max(high, corner.texcoord.y);
            }
        }
        t_range[(count == 4) ? 0 : 1] = {low, high};
        float seam_t = 1.0e9f;
        for (const glm::vec2& t : written.get_vertex_texcoords(0, 4)) {
            seam_t = std::min(seam_t, t.y);
        }
        EXPECT_NEAR(seam_t, 0.0f, 1.0e-5f);
    }
    EXPECT_NEAR(t_range[0][0], t_range[1][0], 1.0e-5f);
    EXPECT_NEAR(t_range[0][1], t_range[1][1], 1.0e-5f);
}

TEST(Kit_blocks, strip_counts_fans_and_ruled_map)
{
    // Two rows along +X at z = 0 and z = -1 on the ground, one metre apart; the second row 1 m behind.
    const auto make_rows = [](Kit_mesh_builder& builder, std::array<uint32_t, 4>& first, std::array<uint32_t, 4>& second) {
        for (uint32_t i = 0; i < 4; ++i) {
            first[i] = builder.add_vertex(glm::vec3{static_cast<float>(i), 0.0f, 0.0f});
        }
        for (uint32_t i = 0; i < 4; ++i) {
            second[i] = builder.add_vertex(glm::vec3{static_cast<float>(i), 0.0f, -1.0f});
        }
    };
    {
        Kit_mesh_builder builder;
        std::array<uint32_t, 4> first{};
        std::array<uint32_t, 4> second{};
        make_rows(builder, first, second);
        builder.add_strip(first, second, Kit_strip_path::open, Kit_strip_map::ruled);
        EXPECT_EQ(builder.get_facet_count(), 3u);
        const Written_mesh written{builder};
        expect_mapped_unmirrored(written);
        // s along the first row, t the ruling's length on the first row and 0 on the second.
        for (const std::vector<Written_corner>& facet : written.facets) {
            for (const Written_corner& corner : facet) {
                expect_near(corner.texcoord, glm::vec2{corner.position.x, 1.0f + corner.position.z});
            }
        }
    }
    {
        // A fan: the second row one repeated point; ruled, its corner at the middle s of each cell.
        Kit_mesh_builder builder;
        std::array<uint32_t, 4> first{};
        std::array<uint32_t, 4> unused{};
        make_rows(builder, first, unused);
        const uint32_t apex = builder.add_vertex(glm::vec3{1.5f, 0.0f, -1.0f});
        const std::array<uint32_t, 4> fan{apex, apex, apex, apex};
        builder.add_strip(first, fan, Kit_strip_path::open, Kit_strip_map::ruled);
        EXPECT_EQ(builder.get_facet_count(), 3u);
        const Written_mesh written{builder};
        EXPECT_EQ(written.get_triangle_count(), 3u);
        expect_mapped_unmirrored(written);
        expect_near(written.facets[1][2].texcoord, glm::vec2{1.5f, 0.0f});
    }
    {
        // Closed rows of a square tube: a cell back to index 0, whose s is the whole length around.
        const std::array<glm::vec3, 4> top = make_square_top();
        Kit_mesh_builder builder;
        std::array<uint32_t, 4> upper{};
        std::array<uint32_t, 4> lower{};
        for (uint32_t i = 0; i < 4; ++i) {
            upper[i] = builder.add_vertex(top[i]);
            lower[i] = builder.add_vertex(top[i] - glm::vec3{0.0f, 1.0f, 0.0f});
        }
        builder.add_strip(lower, upper, Kit_strip_path::closed, Kit_strip_map::ruled);
        EXPECT_EQ(builder.get_facet_count(), 4u);
        const Written_mesh written{builder};
        expect_mapped_unmirrored(written);
        EXPECT_NEAR(written.facets[3][1].texcoord.x, 2.4f, 1.0e-5f);
        EXPECT_NEAR(written.facets[0][0].texcoord.x, 0.0f, 1.0e-5f);
    }
    {
        // From the vertices: the parameters the generator gave them.
        Kit_mesh_builder builder;
        std::array<uint32_t, 2> first{};
        std::array<uint32_t, 2> second{};
        first[0]  = builder.add_vertex(glm::vec3{0.0f, 0.0f, 0.0f},  glm::vec2{5.0f, 1.0f});
        first[1]  = builder.add_vertex(glm::vec3{1.0f, 0.0f, 0.0f},  glm::vec2{6.0f, 1.0f});
        second[0] = builder.add_vertex(glm::vec3{0.0f, 0.0f, -1.0f}, glm::vec2{5.0f, 0.0f});
        second[1] = builder.add_vertex(glm::vec3{1.0f, 0.0f, -1.0f}, glm::vec2{6.0f, 0.0f});
        builder.add_strip(first, second);
        const Written_mesh written{builder};
        ASSERT_EQ(written.facets.size(), 1u);
        expect_near(written.facets[0][0].texcoord, glm::vec2{5.0f, 1.0f});
        expect_near(written.facets[0][2].texcoord, glm::vec2{6.0f, 0.0f});
    }
}


// A flat leaf in the XZ plane facing +Y: the hub at the origin, its tip at +X, its back at x = -0.5, half a metre wide.
auto make_diamond_leaf() -> std::array<glm::vec3, 5>
{
    return std::array<glm::vec3, 5>{
        glm::vec3{0.0f, 0.0f, 0.0f}, glm::vec3{2.0f, 0.0f, 0.0f}, glm::vec3{0.5f, 0.0f, -0.5f}, glm::vec3{-0.5f, 0.0f, 0.0f}, glm::vec3{0.5f, 0.0f, 0.5f}
    };
}

TEST(Kit_blocks, leaf_frame_bounds_the_points)
{
    const std::array<glm::vec3, 5> top   = make_diamond_leaf();
    const Kit_leaf_frame           frame = make_kit_leaf_frame(top, glm::vec3{0.0f}, glm::vec3{1.0f, 0.0f, 0.0f}, glm::vec3{0.0f, 1.0f, 0.0f});
    expect_near(glm::vec2{frame.tip.x, frame.attachment.x}, glm::vec2{2.0f, -0.5f});
    EXPECT_NEAR(glm::length(frame.across), 0.5f, 1.0e-6f);
    // The upper face is the one facing the given normal.
    EXPECT_GT(glm::dot(glm::cross(frame.attachment - frame.tip, frame.across), glm::vec3{0.0f, 1.0f, 0.0f}), 0.0f);
}

TEST(Kit_blocks, leaf_shell_facet_counts_and_rim_quads)
{
    const std::array<glm::vec3, 5> top    = make_diamond_leaf();
    const Kit_leaf_frame           frame  = make_kit_leaf_frame(top, glm::vec3{0.0f}, glm::vec3{1.0f, 0.0f, 0.0f}, glm::vec3{0.0f, 1.0f, 0.0f});
    const glm::vec3                offset{0.0f, -0.1f, 0.0f};
    {
        // Closed: a fan over each face and a quad of the rim wall per span.
        Kit_mesh_builder builder;
        static_cast<void>(builder.add_vertex(glm::vec3{5.0f}));
        const uint32_t first = add_leaf_shell(builder, Kit_leaf_shell{.top = top, .offset = offset, .rim = Kit_shell_rim::closed, .frame = frame});
        EXPECT_EQ(first, 1u);
        EXPECT_EQ(builder.get_positions().size(), 11u);
        EXPECT_EQ(builder.get_positions()[first + 5 + 2], top[2] + offset);
        const Written_mesh written{builder};
        ASSERT_EQ(written.facets.size(), 12u);
        EXPECT_EQ(written.get_triangle_count(), 16u);
        EXPECT_EQ(std::count_if(written.facets.begin(), written.facets.end(), [](const std::vector<Written_corner>& facet) { return facet.size() == 4; }), 4);
    }
    {
        // Open: the rim from its first point to its last, two spans, and a quad end wall at each end.
        const std::array<glm::vec3, 4> fan{top[0], top[4], top[1], top[2]};
        Kit_mesh_builder builder;
        static_cast<void>(add_leaf_shell(builder, Kit_leaf_shell{.top = fan, .offset = offset, .rim = Kit_shell_rim::open, .frame = frame}));
        const Written_mesh written{builder};
        ASSERT_EQ(written.facets.size(), 8u);
        EXPECT_EQ(written.get_triangle_count(), 12u);
        EXPECT_EQ(std::count_if(written.facets.begin(), written.facets.end(), [](const std::vector<Written_corner>& facet) { return facet.size() == 4; }), 4);
        expect_mapped_unmirrored(written);
    }
}

// An open fan whose end walls meet at the hub almost in one plane: every wall edge is hard and the end walls agree there.
TEST(Kit_blocks, leaf_shell_walls_continue_at_the_hub)
{
    std::vector<glm::vec3> top{glm::vec3{0.0f}};
    const float half_angle = glm::radians(91.25f);
    for (int i = 0; i <= 4; ++i) {
        const float phi = -half_angle + ((2.0f * half_angle) * static_cast<float>(i) / 4.0f);
        top.push_back(glm::vec3{std::cos(phi), 0.0f, std::sin(phi)});
    }
    const Kit_leaf_frame frame = make_kit_leaf_frame(top, glm::vec3{0.0f}, glm::vec3{1.0f, 0.0f, 0.0f}, glm::vec3{0.0f, 1.0f, 0.0f});
    Kit_mesh_builder builder;
    static_cast<void>(add_leaf_shell(builder, Kit_leaf_shell{.top = top, .offset = glm::vec3{0.0f, -0.02f, 0.0f}, .rim = Kit_shell_rim::open, .frame = frame}));
    GEO::Mesh mesh{3, true};
    builder.write(mesh);
    const Kit_texcoord_report report = check_kit_texcoords(mesh, builder.get_crease_degrees());
    EXPECT_EQ(report.discontinuous, 0u) << (report.problems.empty() ? std::string{} : report.problems.front());
}

// A sheared box's faces meet within the crease angle; each maps in its own plane, so every edge is hard.
TEST(Kit_blocks, sheared_box_edges_are_hard)
{
    Kit_mesh_builder builder{50.0f};
    const Kit_frame frame{.x = glm::vec3{1.0f, 0.0f, 0.0f}, .y = glm::vec3{1.2f, 1.0f, 0.0f}, .z = glm::vec3{0.0f, 0.0f, 1.0f}};
    builder.add_box(frame, glm::vec3{0.0f}, glm::vec3{0.2f, 2.0f, 0.2f}, Kit_box_map{.mode = Kit_box_map_mode::along, .axis = Kit_axis::y});
    GEO::Mesh mesh{3, true};
    builder.write(mesh);
    const Kit_texcoord_report report = check_kit_texcoords(mesh, builder.get_crease_degrees());
    EXPECT_EQ(report.discontinuous, 0u) << (report.problems.empty() ? std::string{} : report.problems.front());
    GEO::AttributesManager& attributes = mesh.facet_corners.attributes();
    ASSERT_TRUE(attributes.is_defined(erhe::geometry::Attribute_descriptors::s_normal.present_name));
    erhe::geometry::Attribute_present<GEO::vec3f> normal{attributes, erhe::geometry::Attribute_descriptors::s_normal};
    const auto position = [&mesh](const GEO::index_t f, const GEO::index_t c) -> glm::vec3 {
        const GEO::vec3f p = erhe::geometry::get_pointf(mesh.vertices, mesh.facets.vertex(f, c));
        return glm::vec3{p.x, p.y, p.z};
    };
    for (GEO::index_t f = 0; f < mesh.facets.nb(); ++f) {
        const glm::vec3 facet_normal = glm::normalize(glm::cross(position(f, 1) - position(f, 0), position(f, 2) - position(f, 0)));
        for (GEO::index_t c = 0; c < mesh.facets.nb_vertices(f); ++c) {
            const GEO::index_t corner = mesh.facets.corner(f, c);
            ASSERT_TRUE(normal.has(corner)) << f;
            const GEO::vec3f n = normal.get(corner);
            EXPECT_GT(glm::dot(glm::vec3{n.x, n.y, n.z}, facet_normal), 0.9999f) << f;
        }
    }
}

TEST(Kit_blocks, leaf_shell_maps_fitted_on_both_faces)
{
    const std::array<glm::vec3, 5> top   = make_diamond_leaf();
    const Kit_leaf_frame           frame = make_kit_leaf_frame(top, glm::vec3{0.0f}, glm::vec3{1.0f, 0.0f, 0.0f}, glm::vec3{0.0f, 1.0f, 0.0f});
    Kit_mesh_builder builder;
    static_cast<void>(add_leaf_shell(builder, Kit_leaf_shell{.top = top, .offset = glm::vec3{0.0f, -0.1f, 0.0f}, .rim = Kit_shell_rim::closed, .frame = frame}));
    const Written_mesh written{builder};
    expect_mapped_unmirrored(written); // both faces and the rim walls, each from its own side
    for (const Kit_texture_kind kind : written.kinds) {
        EXPECT_EQ(kind, Kit_texture_kind::fitted);
    }
    glm::vec2 lo{1.0e9f};
    glm::vec2 hi{-1.0e9f};
    for (const std::vector<Written_corner>& facet : written.facets) {
        if (facet.size() != 3) {
            continue; // a rim wall
        }
        // u 0 to 1 across the width, read the other way on the underside; v 0 at the tip, 1 at the back.
        const bool upper = (facet[0].position.y == 0.0f);
        for (const Written_corner& corner : facet) {
            const float u = upper ? (0.5f + corner.position.z) : (0.5f - corner.position.z);
            expect_near(corner.texcoord, glm::vec2{u, (2.0f - corner.position.x) / 2.5f});
            lo = glm::min(lo, corner.texcoord);
            hi = glm::max(hi, corner.texcoord);
        }
    }
    expect_near(lo, glm::vec2{0.0f, 0.0f});
    expect_near(hi, glm::vec2{1.0f, 1.0f});
}

TEST(Kit_blocks, map_fitted_maps_only_the_facets_from_the_first)
{
    Kit_mesh_builder builder;
    builder.add_box(glm::vec3{-1.0f}, glm::vec3{-0.5f});
    const uint32_t first_facet = builder.get_facet_count();
    const uint32_t a = builder.add_vertex(glm::vec3{0.0f, 0.0f, 0.0f});
    const uint32_t b = builder.add_vertex(glm::vec3{1.0f, 0.0f, 0.0f});
    const uint32_t c = builder.add_vertex(glm::vec3{0.0f, 0.0f, -1.0f});
    builder.add_triangle(a, b, c);
    builder.add_triangle(a, c, b);
    builder.map_fitted(first_facet, Kit_leaf_frame{.attachment = glm::vec3{0.0f}, .tip = glm::vec3{1.0f, 0.0f, 0.0f}, .across = glm::vec3{0.0f, 0.0f, 1.0f}});
    const Written_mesh written{builder};
    expect_mapped_unmirrored(written);
    for (uint32_t f = 0; f < first_facet; ++f) {
        EXPECT_EQ(written.kinds[f], Kit_texture_kind::planar); // the upright box
    }
    EXPECT_EQ(written.kinds[first_facet], Kit_texture_kind::fitted);
    EXPECT_EQ(written.kinds[first_facet + 1], Kit_texture_kind::fitted);
    // The same point reads u = 0 on the face up and u = 1 on the face down.
    expect_near(written.facets[first_facet][2].texcoord, glm::vec2{0.0f, 1.0f});
    expect_near(written.facets[first_facet + 1][1].texcoord, glm::vec2{1.0f, 1.0f});
}

TEST(Kit_blocks, map_fitted_maps_the_named_walls_by_t4_about_the_upper_normal)
{
    // A leaf triangle and a wall at right angles to it (a rim): the wall takes the facets named, whatever its angle.
    Kit_mesh_builder builder;
    const uint32_t a = builder.add_vertex(glm::vec3{0.0f, 0.0f, 0.0f});
    const uint32_t b = builder.add_vertex(glm::vec3{1.0f, 0.0f, 0.0f});
    const uint32_t c = builder.add_vertex(glm::vec3{0.0f, 0.0f, -1.0f});
    const uint32_t d = builder.add_vertex(glm::vec3{0.0f, 0.1f, 0.0f});
    const uint32_t e = builder.add_vertex(glm::vec3{0.0f, 0.1f, -1.0f});
    builder.add_triangle(a, b, c);
    builder.add_quad(a, c, e, d);
    const std::array<uint32_t, 1> walls{1};
    builder.map_fitted(0, Kit_leaf_frame{.attachment = glm::vec3{0.0f}, .tip = glm::vec3{1.0f, 0.0f, 0.0f}, .across = glm::vec3{0.0f, 0.0f, 1.0f}}, walls);
    const Written_mesh written{builder};
    expect_mapped_unmirrored(written);
    EXPECT_EQ(written.kinds[0], Kit_texture_kind::fitted);
    EXPECT_EQ(written.kinds[1], Kit_texture_kind::fitted);
    // The wall's own plane in the frame's units, the width 2 and the length 1: its 1 m along the rim is 0.5 in u, about
    // u = 0.5, and its 0.1 m height 0.1 in v.
    glm::vec2 lo{1.0e9f};
    glm::vec2 hi{-1.0e9f};
    for (const auto& corner : written.facets[1]) {
        lo = glm::min(lo, corner.texcoord);
        hi = glm::max(hi, corner.texcoord);
    }
    expect_near(hi - lo, glm::vec2{0.5f, 0.1f});
    EXPECT_NEAR(lo.x, 0.5f, 1.0e-4f);
}

// Every kind of leaf maps fitted: unmirrored on both faces, every corner of its faces with a coordinate in 0 to 1 (the
// tip's v runs on at the last band's rate to about 0) and the walls' u in 0 to 1 (their v runs across the rim, about 0).
TEST(Kit_blocks, add_leaf_maps_fitted_on_every_section)
{
    class Case
    {
    public:
        Kit_leaf_section section;
        int              across;
        float            roll;
    };
    for (const Case& test_case : {Case{Kit_leaf_section::flat, 1, 0.0f}, Case{Kit_leaf_section::thick, 1, 0.0f}, Case{Kit_leaf_section::folded, 1, 0.0f}, Case{Kit_leaf_section::folded, 2, 0.0f}, Case{Kit_leaf_section::flat, 1, 0.5f * pi}}) {
        Kit_leaf leaf;
        leaf.spine   = {glm::vec3{0.0f, 0.0f, 0.0f}, glm::vec3{0.3f, 0.2f, 0.0f}, glm::vec3{0.7f, 0.3f, 0.0f}, glm::vec3{1.0f, 0.1f, 0.0f}};
        leaf.section = test_case.section;
        leaf.across  = test_case.across;
        leaf.roll    = test_case.roll;
        leaf.width   = 0.3f;
        Kit_mesh_builder builder;
        GEO::Mesh        scratch{3, true};
        add_leaf(builder, leaf, scratch);
        const Written_mesh written{builder};
        ASSERT_GT(written.facets.size(), 0u);
        expect_mapped_unmirrored(written);
        for (const Kit_texture_kind kind : written.kinds) {
            EXPECT_EQ(kind, Kit_texture_kind::fitted);
        }
        // The faces are the loft's: the sweep's cells in two triangles and the tip's fan; the walls follow.
        const std::size_t profile_count = (test_case.section == Kit_leaf_section::folded) ? ((test_case.across > 1) ? 10u : 6u) : 4u;
        const std::size_t face_count    = (2 * (static_cast<std::size_t>(leaf.steps) - 1) * profile_count) + profile_count;
        ASSERT_LT(face_count, written.facets.size());
        for (std::size_t f = 0; f < written.facets.size(); ++f) {
            for (const Written_corner& corner : written.facets[f]) {
                EXPECT_GE(corner.texcoord.x, -1.0e-4f) << "facet " << f;
                EXPECT_LE(corner.texcoord.x, 1.0f + 1.0e-4f) << "facet " << f;
                if (f < face_count) {
                    EXPECT_GE(corner.texcoord.y, -1.0e-3f) << "facet " << f;
                    EXPECT_LE(corner.texcoord.y, 1.0f + 1.0e-4f) << "facet " << f;
                }
            }
        }
        const Kit_texcoord_report report = check_kit_texcoords(written.mesh, 30.0f);
        EXPECT_EQ(report.failure_count(), 0u) << (report.problems.empty() ? std::string{"none"} : report.problems.front());
    }
}

// T8 from the sweep's grid: v is 1 less the ring's arc length share and u the profile point's share across, whatever the
// spine does; a spine whose first tangent is square to its chord and leaves that turn by 180 degrees stay unmirrored.
TEST(Kit_blocks, add_leaf_maps_fitted_from_its_grid_on_arching_spines)
{
    const std::array<std::array<glm::vec3, 4>, 3> spines{{
        {glm::vec3{0.0f, 0.0f, 0.0f}, glm::vec3{0.0f, 1.0f, 0.0f}, glm::vec3{1.0f, 1.0f, 0.0f}, glm::vec3{1.0f, 0.0f, 0.0f}},
        {glm::vec3{0.0f, 0.0f, 0.0f}, glm::vec3{0.0f, 1.0f, 0.2f}, glm::vec3{0.8f, 1.4f, 0.4f}, glm::vec3{1.2f, 0.3f, 0.6f}},
        {glm::vec3{0.0f, 0.0f, 0.0f}, glm::vec3{0.6f, 0.8f, 0.0f}, glm::vec3{0.0f, 1.6f, 0.0f}, glm::vec3{-0.6f, 0.8f, 0.0f}}
    }};
    for (std::size_t k = 0; k < spines.size(); ++k) {
        for (const float roll : {0.0f, 0.5f * pi}) {
            Kit_leaf leaf;
            leaf.spine = spines[k];
            leaf.roll  = roll;
            leaf.width = 0.2f;
            Kit_mesh_builder builder;
            GEO::Mesh        scratch{3, true};
            add_leaf(builder, leaf, scratch);
            const Written_mesh written{builder};
            expect_mapped_unmirrored(written);
            const Kit_texcoord_report report = check_kit_texcoords(written.mesh, 30.0f);
            EXPECT_EQ(report.failure_count(), 0u) << k << ": " << (report.problems.empty() ? std::string{"none"} : report.problems.front());
            // The lens's points across: the left edge, the middle below, the right edge, the middle above.
            const std::array<float, 4> shares{0.0f, 0.5f, 1.0f, 0.5f};
            std::array<glm::vec3, 4> bezier_scratch{};
            const Kit_arc_length arc{[&leaf, &bezier_scratch](const float t) -> glm::vec3 {
                return erhe::math::bezier_point(leaf.spine, t, bezier_scratch);
            }};
            const uint32_t    ring_count = static_cast<uint32_t>(leaf.steps);
            const std::size_t face_count = (2 * (ring_count - 1) * 4u) + 4u; // the base cap's walls follow
            for (std::size_t f = 0; f < face_count; ++f) {
                for (const Written_corner& corner : written.facets[f]) {
                    if (corner.vertex >= (ring_count * 4u)) {
                        continue; // the tip
                    }
                    const uint32_t ring  = corner.vertex / 4u;
                    const uint32_t point = corner.vertex % 4u;
                    EXPECT_NEAR(corner.texcoord.y, 1.0f - arc.get_share(static_cast<float>(ring) / static_cast<float>(leaf.steps)), 1.0e-5f) << k << " ring " << ring;
                    const float share = shares[point];
                    EXPECT_TRUE((std::abs(corner.texcoord.x - share) < 1.0e-5f) || (std::abs(corner.texcoord.x - (1.0f - share)) < 1.0e-5f)) << k << " point " << point << " u " << corner.texcoord.x;
                }
            }
        }
    }
}

// Wood by T6: u around the profile from the point nearest the back, v the arc length from the spine's end; the caps by T4.
TEST(Kit_blocks, add_kit_sweep_maps_wood_around_and_along_with_planar_caps)
{
    const auto make_circle = [](const float radius, const int sides) -> std::vector<glm::vec2> {
        std::vector<glm::vec2> profile;
        for (int i = 0; i < sides; ++i) {
            const float angle = 2.0f * pi * static_cast<float>(i) / static_cast<float>(sides);
            profile.emplace_back(radius * std::cos(angle), radius * std::sin(angle));
        }
        return profile;
    };
    // A standing cylinder 4 m long, 1.885 m around: under two tiles, its true length.
    {
        erhe::geometry::shapes::Sweep_parameters parameters;
        parameters.profile     = make_circle(0.3f, 8);
        parameters.spine       = {glm::vec3{0.0f}, glm::vec3{0.0f, 4.0f, 0.0f}};
        parameters.spine_steps = 4;
        Kit_mesh_builder builder;
        GEO::Mesh        scratch{3, true};
        add_kit_sweep(builder, parameters, scratch, Kit_branch_w1::from_scope, 2.0f * pi * 0.3f);
        const Written_mesh written{builder};
        expect_mapped_unmirrored(written);
        std::size_t planar = 0;
        glm::vec2   hi{-1.0e9f};
        glm::vec2   lo{1.0e9f};
        for (std::size_t f = 0; f < written.facets.size(); ++f) {
            if (written.kinds[f] == Kit_texture_kind::planar) {
                ++planar;
                continue;
            }
            for (const Written_corner& corner : written.facets[f]) {
                lo = glm::min(lo, corner.texcoord);
                hi = glm::max(hi, corner.texcoord);
                // v from the top end: 0 at y = 4.
                EXPECT_NEAR(corner.texcoord.y, (4.0f - corner.position.y) / c_kit_metres_per_tile, 1.0e-4f);
            }
        }
        EXPECT_EQ(planar, 2u); // the two caps of 8 corners
        expect_near(lo, glm::vec2{0.0f});
        expect_near(hi, glm::vec2{2.0f * pi * 0.3f, 4.0f} / c_kit_metres_per_tile, 1.0e-3f);
        // The seam (u = 0) at the profile point nearest the back (-Z).
        float back_z = 1.0e9f;
        for (const std::vector<Written_corner>& facet : written.facets) {
            for (const Written_corner& corner : facet) {
                back_z = std::min(back_z, corner.position.z);
            }
        }
        for (std::size_t f = 0; f < written.facets.size(); ++f) {
            for (const Written_corner& corner : written.facets[f]) {
                if ((written.kinds[f] != Kit_texture_kind::planar) && (corner.position.z < (back_z + 1.0e-5f))) {
                    EXPECT_TRUE((std::abs(corner.texcoord.x) < 1.0e-4f) || (std::abs(corner.texcoord.x - hi.x) < 1.0e-4f)) << corner.texcoord.x;
                }
            }
        }
        EXPECT_EQ(check_kit_texcoords(written.mesh, 30.0f).failure_count(), 0u);
    }
    // Tapered to a point, widest at 1.2 times a 0.5 m radius: 3.77 m around the widest key, rounded to 4 tiles (Q2); the
    // tip's corners take the middle u of their base edges and v 0 (T7).
    {
        erhe::geometry::shapes::Sweep_parameters parameters;
        parameters.profile     = make_circle(0.5f, 8);
        parameters.spine       = {glm::vec3{0.0f}, glm::vec3{0.0f, 3.0f, 0.0f}};
        parameters.spine_steps = 6;
        parameters.taper       = {glm::vec2{0.0f, 1.0f}, glm::vec2{0.5f, 1.2f}, glm::vec2{1.0f, 0.0f}};
        Kit_mesh_builder builder;
        GEO::Mesh        scratch{3, true};
        add_kit_sweep(builder, parameters, scratch, Kit_branch_w1::from_scope, 2.0f * pi * 0.5f);
        const Written_mesh written{builder};
        expect_mapped_unmirrored(written);
        const uint32_t tip = static_cast<uint32_t>(6 * 8);
        float          u_max = 0.0f;
        std::size_t    tip_corners = 0;
        for (std::size_t f = 0; f < written.facets.size(); ++f) {
            const std::vector<Written_corner>& facet = written.facets[f];
            for (std::size_t c = 0; c < facet.size(); ++c) {
                if (written.kinds[f] != Kit_texture_kind::planar) {
                    u_max = std::max(u_max, facet[c].texcoord.x);
                }
                if (facet[c].vertex != tip) {
                    continue;
                }
                ++tip_corners;
                EXPECT_NEAR(facet[c].texcoord.y, 0.0f, 1.0e-5f);
                const glm::vec2 base0 = facet[(c + 1) % 3].texcoord;
                const glm::vec2 base1 = facet[(c + 2) % 3].texcoord;
                EXPECT_NEAR(facet[c].texcoord.x, 0.5f * (base0.x + base1.x), 1.0e-5f);
            }
        }
        EXPECT_EQ(tip_corners, 8u);
        EXPECT_NEAR(u_max, 4.0f / c_kit_metres_per_tile, 1.0e-4f);
        // K5: the tip's fan edges are poles, the one on the seam too (U10).
        const Kit_texcoord_report report = check_kit_texcoords(written.mesh, 80.0f);
        EXPECT_EQ(report.discontinuous, 0u) << (report.problems.empty() ? std::string{"none"} : report.problems.front());
        EXPECT_EQ(report.pole, 8u);
        EXPECT_EQ(report.whole_seams, 5u);
    }
}

TEST(Kit_blocks, planar_kind_marks_projections_in_the_facet_plane)
{
    Kit_mesh_builder builder;
    builder.add_box(glm::vec3{0.0f}, glm::vec3{1.0f});                                                // 0 - 5 upright
    builder.add_box(Kit_frame{}, glm::vec3{0.0f}, glm::vec3{4.0f, 0.5f, 0.5f}, make_kit_box_map_along(Kit_axis::x)); // 6 - 11
    const uint32_t first_facet = builder.get_facet_count();
    const uint32_t a = builder.add_vertex(glm::vec3{0.0f, 0.0f, 0.0f});
    const uint32_t b = builder.add_vertex(glm::vec3{1.0f, 0.0f, 0.0f});
    const uint32_t c = builder.add_vertex(glm::vec3{0.0f, 0.0f, -1.0f});
    builder.add_triangle(a, b, c);
    builder.map_planar(first_facet, Kit_texture_frame{});
    const Written_mesh written{builder};
    for (std::size_t f = 0; f < 6; ++f) {
        EXPECT_EQ(written.kinds[f], Kit_texture_kind::planar) << f;
    }
    // Along x: the faces across y and z run along the member (metric), the faces across x are its upright ends.
    for (std::size_t k = 0; k < 6; ++k) {
        EXPECT_EQ(written.kinds[6 + k], ((k % 3) == 0) ? Kit_texture_kind::planar : Kit_texture_kind::metric) << k;
    }
    EXPECT_EQ(written.kinds[first_facet], Kit_texture_kind::planar);
    // Planar facets are written in tiles, as metric ones.
    expect_near(written.facets[first_facet][1].texcoord, glm::vec2{1.0f, 0.0f} / c_kit_metres_per_tile);
}

TEST(Kit_blocks, map_projected_runs_on_across_facets)
{
    // A level quad and a quad sloping up toward -Z from its back edge, projected from above: u along X, v along Z.
    Kit_mesh_builder builder;
    builder.add_box(glm::vec3{5.0f}, glm::vec3{6.0f});
    const uint32_t first_facet = builder.get_facet_count();
    const uint32_t p0 = builder.add_vertex(glm::vec3{0.0f, 0.0f,  1.0f});
    const uint32_t p1 = builder.add_vertex(glm::vec3{2.0f, 0.0f,  1.0f});
    const uint32_t p2 = builder.add_vertex(glm::vec3{2.0f, 0.0f,  0.0f});
    const uint32_t p3 = builder.add_vertex(glm::vec3{0.0f, 0.0f,  0.0f});
    const uint32_t p4 = builder.add_vertex(glm::vec3{2.0f, 1.0f, -1.0f});
    const uint32_t p5 = builder.add_vertex(glm::vec3{0.0f, 1.0f, -1.0f});
    builder.add_quad(p0, p1, p2, p3);
    builder.add_quad(p3, p2, p4, p5);
    const Kit_texture_frame above{.origin = glm::vec3{0.0f}, .x_axis = glm::vec3{1.0f, 0.0f, 0.0f}, .up_axis = glm::vec3{0.0f, 0.0f, -1.0f}};
    builder.map_projected(first_facet, above);
    const Written_mesh written{builder};
    expect_mapped_unmirrored(written);
    for (std::size_t f = first_facet; f < written.facets.size(); ++f) {
        EXPECT_EQ(written.kinds[f], Kit_texture_kind::metric);
        for (const Written_corner& corner : written.facets[f]) {
            expect_near(corner.texcoord, glm::vec2{corner.position.x, corner.position.z} / c_kit_metres_per_tile);
        }
    }
    // The facets before first_facet keep their map.
    EXPECT_EQ(written.kinds[0], Kit_texture_kind::planar);
    // From the front (+Z): u along X, v down.
    Kit_mesh_builder front;
    const uint32_t f0 = front.add_vertex(glm::vec3{0.0f, 0.0f, 0.0f});
    const uint32_t f1 = front.add_vertex(glm::vec3{1.0f, 0.0f, 0.0f});
    const uint32_t f2 = front.add_vertex(glm::vec3{1.0f, 2.0f, 0.5f});
    front.add_triangle(f0, f1, f2);
    front.map_projected(0, Kit_texture_frame{});
    const Written_mesh front_written{front};
    expect_mapped_unmirrored(front_written);
    expect_near(front_written.facets[0][2].texcoord, glm::vec2{1.0f, -2.0f} / c_kit_metres_per_tile);
}

TEST(Kit_blocks, sweep_station_s_holds_across_station_counts)
{
    // A quarter circle of radius 2 about +Y at two station counts: s from the true arc length is equal at the middle
    // and at the end station.
    const float radius = 2.0f;
    std::array<std::array<float, 2>, 2> s_values{};
    for (const int count : {4, 8}) {
        std::vector<Kit_sweep_station> stations;
        std::vector<float>             station_s;
        for (int k = 0; k <= count; ++k) {
            const float angle = 0.5f * pi * static_cast<float>(k) / static_cast<float>(count);
            const glm::vec3 travel{-std::sin(angle), 0.0f, -std::cos(angle)};
            const glm::vec3 up{0.0f, 0.1f, 0.0f};
            stations.push_back(Kit_sweep_station{.center = radius * glm::vec3{std::cos(angle), 0.0f, -std::sin(angle)}, .side = 0.1f * glm::cross(glm::vec3{0.0f, 1.0f, 0.0f}, travel), .up = up});
            station_s.push_back(radius * angle);
        }
        Kit_mesh_builder builder;
        add_sweep(builder, Kit_sweep{.stations = stations, .section = c_rope_section, .station_s = station_s});
        const Written_mesh written{builder};
        expect_mapped_unmirrored(written);
        const std::size_t band_facets = static_cast<std::size_t>(count) * 4;
        const std::array<uint32_t, 2> vertices{static_cast<uint32_t>((count / 2) * 4), static_cast<uint32_t>(count * 4)};
        for (std::size_t k = 0; k < 2; ++k) {
            const std::vector<glm::vec2> texcoords = written.get_vertex_texcoords(vertices[k], band_facets);
            ASSERT_FALSE(texcoords.empty());
            for (const glm::vec2& t : texcoords) {
                EXPECT_NEAR(t.x, texcoords.front().x, 1.0e-6f);
            }
            s_values[(count == 4) ? 0 : 1][k] = texcoords.front().x;
        }
    }
    EXPECT_NEAR(s_values[0][0], s_values[1][0], 1.0e-5f);
    EXPECT_NEAR(s_values[0][1], s_values[1][1], 1.0e-5f);
    EXPECT_NEAR(s_values[0][1], radius * 0.5f * pi / c_kit_metres_per_tile, 1.0e-5f);
}

TEST(Kit_blocks, lathe_ring_t_holds_across_ring_counts)
{
    // A dome's profile from its equator to 60 degrees at two ring counts: t from the true arc length is equal at the
    // middle ring.
    const float radius = 1.5f;
    std::array<float, 2> middle_t{};
    for (const int bands : {2, 4}) {
        std::vector<Kit_lathe_ring> rings;
        std::vector<float>          ring_t;
        for (int k = 0; k <= bands; ++k) {
            const float angle = (pi / 3.0f) * static_cast<float>(k) / static_cast<float>(bands);
            rings.push_back(Kit_lathe_ring{.radius = radius * std::cos(angle), .y = radius * std::sin(angle)});
            ring_t.push_back(radius * angle);
        }
        Kit_mesh_builder builder;
        add_lathe(builder, Kit_frame{}, Kit_lathe{.rings = rings, .segments = 8, .ring_t = ring_t});
        const Written_mesh written{builder};
        expect_mapped_unmirrored(written);
        const uint32_t middle = static_cast<uint32_t>((bands / 2) * 8);
        const std::vector<glm::vec2> texcoords = written.get_vertex_texcoords(middle, static_cast<std::size_t>(bands) * 8);
        ASSERT_FALSE(texcoords.empty());
        for (const glm::vec2& t : texcoords) {
            EXPECT_NEAR(t.y, texcoords.front().y, 1.0e-6f);
        }
        middle_t[(bands == 2) ? 0 : 1] = texcoords.front().y;
    }
    EXPECT_NEAR(middle_t[0], middle_t[1], 1.0e-5f);
    EXPECT_NEAR(middle_t[0], radius * (pi / 6.0f) / c_kit_metres_per_tile, 1.0e-5f); // below the top ring
}

TEST(Kit_blocks, flat_fan_end_maps_upright)
{
    // A cylinder whose top is a fan to a point in the top ring's plane: the fan maps by T4 as a polygon cap would.
    const std::array<Kit_lathe_ring, 2> rings{{{0.5f, 0.0f}, {0.5f, 1.0f}}};
    Kit_mesh_builder builder;
    add_lathe(builder, Kit_frame{}, Kit_lathe{.rings = rings, .segments = 6, .top = Kit_lathe_cap::point, .top_y = 1.0f});
    EXPECT_EQ(builder.get_facet_count(), 13u); // geometry as before: 6 bands, the bottom polygon, a fan of 6
    const Written_mesh written{builder};
    expect_mapped_unmirrored(written);
    for (std::size_t f = 7; f < 13; ++f) {
        EXPECT_EQ(written.kinds[f], Kit_texture_kind::planar);
        for (const Written_corner& corner : written.facets[f]) {
            expect_near(corner.texcoord, glm::vec2{corner.position.x, corner.position.z} / c_kit_metres_per_tile);
        }
    }
    // A cone's fan continues the surface map (T7).
    Kit_mesh_builder cone;
    add_lathe(cone, Kit_frame{}, Kit_lathe{.rings = rings, .segments = 6, .top = Kit_lathe_cap::point, .top_y = 1.5f});
    const Written_mesh cone_written{cone};
    EXPECT_EQ(cone_written.kinds[7], Kit_texture_kind::metric);
}

TEST(Kit_blocks, end_cell_slots_name_each_fan_cell)
{
    const std::vector<glm::vec3> points = make_square_rings(2);
    const std::array<uint32_t, 8> end_cell_slots{10, 11, 12, 13, 20, 21, 22, 23};
    Kit_mesh_builder builder;
    builder.set_slot(5);
    add_loft(builder, Kit_loft{
        .points         = points,
        .point_count    = 4,
        .first_end      = Kit_loft_end::fan,
        .last_end       = Kit_loft_end::fan,
        .first_point    = glm::vec3{0.0f, -0.5f, 0.0f},
        .last_point     = glm::vec3{0.0f, 1.5f, 0.0f},
        .end_cell_slots = end_cell_slots
    });
    EXPECT_EQ(builder.get_slot(), 5u);
    ASSERT_EQ(builder.get_facet_count(), 12u);
    const Written_mesh written{builder};
    std::vector<uint32_t> slots;
    read_kit_facet_slots(written.mesh, slots);
    for (std::size_t f = 0; f < 4; ++f) {
        EXPECT_EQ(slots[f], 5u);
    }
    for (std::size_t k = 0; k < 8; ++k) {
        EXPECT_EQ(slots[4 + k], end_cell_slots[k]);
    }
}

} // anonymous namespace
