#include "navigation/navigation_build.hpp"
#include "navigation/navigation_mesh.hpp"
#include "navigation/navigation_mesh_io.hpp"
#include "navigation/navigation_span_tops.hpp"

#include <DetourNavMesh.h>
#include <Recast.h>

#include <glm/glm.hpp>
#include <gtest/gtest.h>
#include <taskflow/taskflow.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <limits>
#include <memory>
#include <set>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace {

using editor::Navigation_area;
using editor::Navigation_build_settings;
using editor::Navigation_input;
using editor::Navigation_input_mesh;
using editor::Navigation_mesh;
using editor::Navigation_polygon;
using editor::Navigation_seed_result;
using editor::Navigation_triangle_area;

class Test_geometry
{
public:
    std::vector<glm::vec3>                positions;
    std::vector<uint32_t>                 indices;
    std::vector<Navigation_triangle_area> areas; // empty: Recast's slope test

    [[nodiscard]] auto get_triangle_count() const -> std::size_t
    {
        return indices.size() / 3;
    }

    // The triangles from first_triangle on get the area; earlier ones without an area get walkable.
    void set_areas_from(const std::size_t first_triangle, const Navigation_triangle_area area)
    {
        areas.resize(get_triangle_count(), Navigation_triangle_area::walkable);
        for (std::size_t i = first_triangle; i < areas.size(); ++i) {
            areas[i] = area;
        }
    }

    // Corners in an order whose (a, b, c) normal points up for walkable faces.
    void add_quad(const glm::vec3& a, const glm::vec3& b, const glm::vec3& c, const glm::vec3& d)
    {
        const uint32_t base = static_cast<uint32_t>(positions.size());
        positions.push_back(a);
        positions.push_back(b);
        positions.push_back(c);
        positions.push_back(d);
        indices.insert(indices.end(), {base + 0, base + 1, base + 2, base + 0, base + 2, base + 3});
    }

    void add_floor(const float x0, const float z0, const float x1, const float z1, const float y)
    {
        add_quad({x0, y, z0}, {x0, y, z1}, {x1, y, z1}, {x1, y, z0});
    }

    void add_box(const glm::vec3& lo, const glm::vec3& hi)
    {
        add_floor(lo.x, lo.z, hi.x, hi.z, hi.y);                                         // top
        add_quad({lo.x, lo.y, lo.z}, {hi.x, lo.y, lo.z}, {hi.x, lo.y, hi.z}, {lo.x, lo.y, hi.z}); // bottom
        add_quad({lo.x, lo.y, lo.z}, {lo.x, hi.y, lo.z}, {hi.x, hi.y, lo.z}, {hi.x, lo.y, lo.z});
        add_quad({lo.x, lo.y, hi.z}, {hi.x, lo.y, hi.z}, {hi.x, hi.y, hi.z}, {lo.x, hi.y, hi.z});
        add_quad({lo.x, lo.y, lo.z}, {lo.x, lo.y, hi.z}, {lo.x, hi.y, hi.z}, {lo.x, hi.y, lo.z});
        add_quad({hi.x, lo.y, lo.z}, {hi.x, hi.y, lo.z}, {hi.x, hi.y, hi.z}, {hi.x, lo.y, hi.z});
    }

    [[nodiscard]] auto make_input() const -> Navigation_input
    {
        Navigation_input input;
        input.meshes.push_back(Navigation_input_mesh{.positions = positions, .triangle_indices = indices, .triangle_areas = areas});
        return input;
    }
};

[[nodiscard]] auto build(const Test_geometry& geometry, const Navigation_build_settings& settings = {}) -> std::unique_ptr<Navigation_mesh>
{
    tf::Executor executor{4};
    std::string  error;
    std::size_t  last_done  = 0;
    std::size_t  last_total = 0;
    std::unique_ptr<Navigation_mesh> mesh = editor::build_navigation_mesh(
        geometry.make_input(), settings, executor,
        [&last_done, &last_total](const std::size_t done, const std::size_t total) {
            last_done  = done;
            last_total = total;
        },
        {},
        error
    );
    EXPECT_TRUE(mesh) << error;
    EXPECT_EQ(last_done, last_total);
    return mesh;
}

[[nodiscard]] auto point_in_triangle_xz(const glm::vec2& p, const glm::vec3& a, const glm::vec3& b, const glm::vec3& c) -> bool
{
    const auto edge = [&p](const glm::vec3& u, const glm::vec3& v) -> float {
        return ((v.x - u.x) * (p.y - u.z)) - ((v.z - u.z) * (p.x - u.x));
    };
    const float e0 = edge(a, b);
    const float e1 = edge(b, c);
    const float e2 = edge(c, a);
    return ((e0 >= 0.0f) && (e1 >= 0.0f) && (e2 >= 0.0f)) || ((e0 <= 0.0f) && (e1 <= 0.0f) && (e2 <= 0.0f));
}

// Whether a polygon whose detail triangles lie between y_min and y_max covers the xz point.
[[nodiscard]] auto covered(const Navigation_mesh& mesh, const glm::vec2& p, const float y_min, const float y_max) -> bool
{
    const std::span<const glm::vec3> vertices = mesh.get_detail_triangle_vertices();
    for (std::size_t t = 0; (t + 2) < vertices.size(); t += 3) {
        const glm::vec3& a = vertices[t];
        const glm::vec3& b = vertices[t + 1];
        const glm::vec3& c = vertices[t + 2];
        if ((a.y < y_min) || (a.y > y_max)) {
            continue;
        }
        if (point_in_triangle_xz(p, a, b, c)) {
            return true;
        }
    }
    return false;
}

[[nodiscard]] auto area_between(const Navigation_mesh& mesh, const float y_min, const float y_max) -> double
{
    double area = 0.0;
    for (uint32_t i = 0, end = static_cast<uint32_t>(mesh.get_polygons().size()); i < end; ++i) {
        const float y = mesh.get_polygon_centroid(i).y;
        if ((y >= y_min) && (y <= y_max)) {
            area += static_cast<double>(mesh.get_polygons()[i].area);
        }
    }
    return area;
}

// Side of the floor left after the erosion band of agent_radius (in whole cells) on both sides.
[[nodiscard]] auto eroded_side(const float side, const Navigation_build_settings& settings) -> double
{
    const rcConfig config = editor::make_recast_config(settings);
    return static_cast<double>(side) - (2.0 * static_cast<double>(config.walkableRadius) * static_cast<double>(settings.cell_size));
}

} // anonymous namespace

TEST(Navigation, recast_config_converts_meters_to_cells)
{
    const Navigation_build_settings settings{};
    const rcConfig config = editor::make_recast_config(settings);
    EXPECT_EQ(config.walkableHeight,  18);  // 1.8 / 0.1, rounded up
    EXPECT_EQ(config.walkableClimb,   4);   // 0.4 / 0.1, rounded down
    EXPECT_EQ(config.walkableRadius,  2);   // 0.3 / 0.15, rounded up
    EXPECT_EQ(config.minRegionArea,   64);  // (1.2 / 0.15)^2
    EXPECT_EQ(config.mergeRegionArea, 400); // (3.0 / 0.15)^2
    EXPECT_EQ(config.tileSize,        128); // 19.2 / 0.15
    EXPECT_EQ(config.maxEdgeLen,      80);  // 12 / 0.15
    EXPECT_EQ(config.borderSize,      5);
}

TEST(Navigation, recast_config_detail_sample_distance_is_at_least_one_cell)
{
    // Recast's detail build never ends at a sample distance of 0 (doc/editor/navigation.md "Settings").
    Navigation_build_settings settings{};
    settings.cell_size              = 1.0f;
    settings.detail_sample_distance = 0.9f;
    EXPECT_EQ(editor::make_recast_config(settings).detailSampleDist, 1.0f);
    settings.detail_sample_distance = 0.0f;
    EXPECT_EQ(editor::make_recast_config(settings).detailSampleDist, 1.0f);
    settings.detail_sample_distance = 6.0f;
    EXPECT_EQ(editor::make_recast_config(settings).detailSampleDist, 6.0f);
    EXPECT_EQ(editor::make_recast_config(Navigation_build_settings{}).detailSampleDist, Navigation_build_settings{}.detail_sample_distance);
}

TEST(Navigation, floor_20m_is_one_region_minus_erosion_band)
{
    Test_geometry geometry;
    geometry.add_floor(-10.0f, -10.0f, 10.0f, 10.0f, 0.0f);
    const Navigation_build_settings settings{};
    std::unique_ptr<Navigation_mesh> mesh = build(geometry, settings);
    ASSERT_TRUE(mesh);

    const std::vector<glm::vec3>        seeds{glm::vec3{0.0f, 0.0f, 0.0f}};
    std::vector<Navigation_seed_result> results;
    ASSERT_TRUE(mesh->mark_reachable(seeds, settings.get_seed_search_half_extents(), results));
    ASSERT_EQ(results.size(), 1u);
    EXPECT_TRUE(results[0].found);

    const editor::Navigation_totals totals = mesh->get_totals();
    EXPECT_GT(totals.polygon_count, 0u);
    EXPECT_EQ(totals.reachable_polygon_count, totals.polygon_count); // one connected region

    // The erosion band is within 2 cells of agent_radius on every side.
    const double side      = eroded_side(20.0f, settings);
    const double tolerance = 4.0 * static_cast<double>(settings.cell_size);
    EXPECT_GE(totals.reachable_area, (side - tolerance) * (side - tolerance));
    EXPECT_LE(totals.reachable_area, (side + tolerance) * (side + tolerance));
}

TEST(Navigation, box_on_floor_leaves_a_hole)
{
    Test_geometry geometry;
    geometry.add_floor(-10.0f, -10.0f, 10.0f, 10.0f, 0.0f);
    // Lower than agent_height: Recast sees only surfaces, so a taller hollow box would have a walkable inside.
    geometry.add_box({-2.0f, 0.0f, -2.0f}, {2.0f, 1.0f, 2.0f});
    const Navigation_build_settings settings{};
    std::unique_ptr<Navigation_mesh> mesh = build(geometry, settings);
    ASSERT_TRUE(mesh);

    EXPECT_FALSE(covered(*mesh, {0.0f, 0.0f}, -0.5f, 0.5f));
    EXPECT_FALSE(covered(*mesh, {1.9f, 0.0f}, -0.5f, 0.5f));
    EXPECT_TRUE (covered(*mesh, {6.0f, 0.0f}, -0.5f, 0.5f));

    const double side       = eroded_side(20.0f, settings);
    const double floor_area = area_between(*mesh, -0.5f, 0.5f);
    EXPECT_LT(floor_area, (side * side) - (4.0 * 4.0));
}

namespace {

[[nodiscard]] auto ramp_reaches_upper_level(const float angle_degrees, std::size_t& out_upper_polygons) -> bool
{
    const float height = 2.0f;
    const float run    = height / std::tan(glm::radians(angle_degrees));
    Test_geometry geometry;
    geometry.add_floor(-10.0f, -3.0f, 0.0f, 3.0f, 0.0f);
    geometry.add_quad({0.0f, 0.0f, -3.0f}, {0.0f, 0.0f, 3.0f}, {run, height, 3.0f}, {run, height, -3.0f});
    geometry.add_floor(run, -3.0f, run + 10.0f, 3.0f, height);
    const Navigation_build_settings settings{};
    std::unique_ptr<Navigation_mesh> mesh = build(geometry, settings);
    if (!mesh) {
        return false;
    }
    const std::vector<glm::vec3>        seeds{glm::vec3{-5.0f, 0.0f, 0.0f}};
    std::vector<Navigation_seed_result> results;
    EXPECT_TRUE(mesh->mark_reachable(seeds, settings.get_seed_search_half_extents(), results));

    out_upper_polygons = 0;
    std::size_t reachable_upper = 0;
    for (uint32_t i = 0, end = static_cast<uint32_t>(mesh->get_polygons().size()); i < end; ++i) {
        const glm::vec3 centroid = mesh->get_polygon_centroid(i);
        if ((std::abs(centroid.y - height) < 0.3f) && (centroid.x > (run + 1.0f))) {
            ++out_upper_polygons;
            if (mesh->get_polygons()[i].reachable) {
                ++reachable_upper;
            }
        }
    }
    return (out_upper_polygons > 0) && (reachable_upper == out_upper_polygons);
}

} // anonymous namespace

TEST(Navigation, ramp_30_degrees_connects_two_levels)
{
    std::size_t upper_polygons = 0;
    EXPECT_TRUE(ramp_reaches_upper_level(30.0f, upper_polygons));
    EXPECT_GT(upper_polygons, 0u);
}

TEST(Navigation, ramp_60_degrees_does_not_connect)
{
    std::size_t upper_polygons = 0;
    EXPECT_FALSE(ramp_reaches_upper_level(60.0f, upper_polygons));
    EXPECT_GT(upper_polygons, 0u); // the upper level is present, only not reachable
}

TEST(Navigation, platform_1m_above_floor_is_present_and_not_reachable)
{
    Test_geometry geometry;
    geometry.add_floor(-10.0f, -10.0f, 10.0f, 10.0f, 0.0f);
    geometry.add_box({2.0f, 0.9f, 2.0f}, {6.0f, 1.0f, 6.0f});
    const Navigation_build_settings settings{};
    std::unique_ptr<Navigation_mesh> mesh = build(geometry, settings);
    ASSERT_TRUE(mesh);

    const std::vector<glm::vec3>        seeds{glm::vec3{-8.0f, 0.0f, -8.0f}};
    std::vector<Navigation_seed_result> results;
    ASSERT_TRUE(mesh->mark_reachable(seeds, settings.get_seed_search_half_extents(), results));

    std::size_t platform_polygons  = 0;
    std::size_t platform_reachable = 0;
    std::size_t floor_reachable    = 0;
    for (uint32_t i = 0, end = static_cast<uint32_t>(mesh->get_polygons().size()); i < end; ++i) {
        const glm::vec3 centroid  = mesh->get_polygon_centroid(i);
        const bool      reachable = mesh->get_polygons()[i].reachable;
        if ((std::abs(centroid.y - 1.0f) < 0.2f) && (centroid.x > 2.0f) && (centroid.x < 6.0f) && (centroid.z > 2.0f) && (centroid.z < 6.0f)) {
            ++platform_polygons;
            platform_reachable += reachable ? 1 : 0;
        } else if (std::abs(centroid.y) < 0.2f) {
            floor_reachable += reachable ? 1 : 0;
        }
    }
    EXPECT_GT(platform_polygons, 0u);
    EXPECT_EQ(platform_reachable, 0u);
    EXPECT_GT(floor_reachable, 0u);
    EXPECT_FALSE(covered(*mesh, {4.0f, 4.0f}, -0.5f, 0.5f)); // too low a ceiling under the platform
}

TEST(Navigation, seed_10m_above_everything_reports_its_reason)
{
    Test_geometry geometry;
    geometry.add_floor(-10.0f, -10.0f, 10.0f, 10.0f, 0.0f);
    const Navigation_build_settings settings{};
    std::unique_ptr<Navigation_mesh> mesh = build(geometry, settings);
    ASSERT_TRUE(mesh);

    {
        const std::vector<glm::vec3>        seeds{glm::vec3{0.0f, 10.0f, 0.0f}};
        std::vector<Navigation_seed_result> results;
        EXPECT_FALSE(mesh->mark_reachable(seeds, settings.get_seed_search_half_extents(), results));
        ASSERT_EQ(results.size(), 1u);
        EXPECT_FALSE(results[0].found);
        EXPECT_EQ(results[0].reason, "no polygon within 1 m horizontally and 3 m vertically");
        EXPECT_EQ(mesh->get_totals().reachable_polygon_count, 0u);
    }
    {
        const std::vector<glm::vec3>        seeds{glm::vec3{0.0f, 0.0f, 0.0f}, glm::vec3{0.0f, 10.0f, 0.0f}};
        std::vector<Navigation_seed_result> results;
        EXPECT_TRUE(mesh->mark_reachable(seeds, settings.get_seed_search_half_extents(), results));
        ASSERT_EQ(results.size(), 2u);
        EXPECT_TRUE (results[0].found);
        EXPECT_NEAR (results[0].point.y, 0.0f, 0.2f);
        EXPECT_FALSE(results[1].found);
        EXPECT_FALSE(results[1].reason.empty());
    }
}

TEST(Navigation, two_builds_of_one_input_give_equal_bytes)
{
    Test_geometry geometry;
    geometry.add_floor(-10.0f, -10.0f, 30.0f, 10.0f, 0.0f);
    geometry.add_box({-2.0f, 0.0f, -2.0f}, {2.0f, 2.0f, 2.0f});
    geometry.add_box({12.0f, 0.9f, 2.0f}, {16.0f, 1.0f, 6.0f});
    const Navigation_build_settings settings{};
    const std::vector<glm::vec3>    seeds{glm::vec3{-8.0f, 0.0f, -8.0f}};

    std::vector<std::vector<uint8_t>> bytes;
    for (int i = 0; i < 2; ++i) {
        std::unique_ptr<Navigation_mesh> mesh = build(geometry, settings);
        ASSERT_TRUE(mesh);
        EXPECT_GT(mesh->get_tile_count(), 1u);
        std::vector<Navigation_seed_result> results;
        ASSERT_TRUE(mesh->mark_reachable(seeds, settings.get_seed_search_half_extents(), results));
        bytes.push_back(editor::write_navigation_mesh(*mesh, editor::Navigation_build_record{}));
    }
    ASSERT_FALSE(bytes[0].empty());
    EXPECT_EQ(bytes[0], bytes[1]);

    // Reading gives the same mesh back, reachable flags included.
    std::string                     error;
    editor::Navigation_build_record record;
    std::unique_ptr<Navigation_mesh> read_back = editor::read_navigation_mesh(bytes[0], record, error);
    ASSERT_TRUE(read_back) << error;
    EXPECT_EQ(editor::write_navigation_mesh(*read_back, record), bytes[0]);
    EXPECT_GT(read_back->get_totals().reachable_polygon_count, 0u);

    std::vector<uint8_t> truncated = bytes[0];
    truncated.resize(truncated.size() / 2);
    EXPECT_FALSE(editor::read_navigation_mesh(truncated, record, error));
    EXPECT_FALSE(error.empty());
}

TEST(Navigation, build_record_round_trips_bit_exactly)
{
    Test_geometry geometry;
    geometry.add_floor(-10.0f, -10.0f, 10.0f, 10.0f, 0.0f);
    std::unique_ptr<Navigation_mesh> mesh = build(geometry);
    ASSERT_TRUE(mesh);
    std::vector<Navigation_seed_result> results;
    ASSERT_TRUE(mesh->mark_reachable(std::vector<glm::vec3>{glm::vec3{1.0f, 0.0f, 1.0f}, glm::vec3{0.0f, 50.0f, 0.0f}}, glm::vec3{1.0f, 3.0f, 1.0f}, results));
    ASSERT_EQ(results.size(), 2u);

    editor::Navigation_build_record record;
    record.seed_search_radius = 1.25f;
    record.seed_search_height = 0x1.000002p+1f; // floats compared for equality survive bit for bit
    record.seeds.push_back(editor::Navigation_record_seed{.uid = "seedUid000000001", .name = "Seed", .point = glm::vec3{0x1.fffffep-1f, -0.0f, 1e-30f}, .result = results[0]});
    record.seeds.push_back(editor::Navigation_record_seed{.uid = "seedUid000000002", .name = "High Seed", .point = glm::vec3{0.0f, 50.0f, 0.0f}, .result = results[1]});
    editor::Navigation_record_input input{.uid = "meshUid000000001", .root_from_node = glm::mat4{1.0f}};
    input.root_from_node[3] = glm::vec4{0x1.234568p-3f, -2.5f, 7.0f, 1.0f};
    input.shape_hashes.push_back(editor::Navigation_shape_hash{.known = true, .bytes = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16}});
    input.shape_hashes.push_back(editor::Navigation_shape_hash{});
    record.input.push_back(input);
    record.input.push_back(editor::Navigation_record_input{.uid = "meshUid000000002"});
    editor::Navigation_record_input terrain_input{.uid = "00000000000000ab", .kind = editor::Navigation_input_kind::terrain, .root_from_node = glm::mat4{1.0f}};
    terrain_input.root_from_node[3] = glm::vec4{-0x1.8p+5f, 0.0f, 0x1.0p-20f, 1.0f};
    terrain_input.content_hash = editor::Navigation_shape_hash{.known = true, .bytes = {16, 15, 14, 13, 12, 11, 10, 9, 8, 7, 6, 5, 4, 3, 2, 1}};
    record.input.push_back(terrain_input);

    const std::vector<uint8_t> bytes = editor::write_navigation_mesh(*mesh, record);
    editor::Navigation_build_record read_record;
    std::string                     error;
    std::unique_ptr<Navigation_mesh> read_back = editor::read_navigation_mesh(bytes, read_record, error);
    ASSERT_TRUE(read_back) << error;
    EXPECT_EQ(std::bit_cast<uint32_t>(read_record.seed_search_radius), std::bit_cast<uint32_t>(record.seed_search_radius));
    EXPECT_EQ(std::bit_cast<uint32_t>(read_record.seed_search_height), std::bit_cast<uint32_t>(record.seed_search_height));
    ASSERT_EQ(read_record.seeds.size(), 2u);
    for (std::size_t i = 0; i < 2; ++i) {
        const editor::Navigation_record_seed& expected = record.seeds[i];
        const editor::Navigation_record_seed& actual   = read_record.seeds[i];
        EXPECT_EQ(actual.uid,  expected.uid);
        EXPECT_EQ(actual.name, expected.name);
        for (int c = 0; c < 3; ++c) {
            EXPECT_EQ(std::bit_cast<uint32_t>(actual.point[c]), std::bit_cast<uint32_t>(expected.point[c]));
            EXPECT_EQ(std::bit_cast<uint32_t>(actual.result.point[c]), std::bit_cast<uint32_t>(expected.result.point[c]));
            EXPECT_EQ(std::bit_cast<uint32_t>(actual.result.seed[c]), std::bit_cast<uint32_t>(expected.result.seed[c]));
        }
        EXPECT_EQ(actual.result.found,   expected.result.found);
        EXPECT_EQ(actual.result.polygon, expected.result.polygon);
        EXPECT_EQ(actual.result.reason,  expected.result.reason);
    }
    EXPECT_TRUE(read_record.seeds[0].result.found);
    EXPECT_FALSE(read_record.seeds[1].result.found);
    EXPECT_FALSE(read_record.seeds[1].result.reason.empty());
    ASSERT_EQ(read_record.input.size(), 3u);
    EXPECT_EQ(read_record.input[0].uid, "meshUid000000001");
    for (int column = 0; column < 4; ++column) {
        for (int row = 0; row < 4; ++row) {
            EXPECT_EQ(std::bit_cast<uint32_t>(read_record.input[0].root_from_node[column][row]), std::bit_cast<uint32_t>(input.root_from_node[column][row]));
        }
    }
    EXPECT_EQ(read_record.input[0].shape_hashes, input.shape_hashes);
    EXPECT_TRUE(read_record.input[1].shape_hashes.empty());
    EXPECT_EQ(read_record.input[0].kind, editor::Navigation_input_kind::mesh);
    EXPECT_EQ(read_record.input[2].kind, editor::Navigation_input_kind::terrain);
    EXPECT_EQ(read_record.input[2].uid, terrain_input.uid);
    EXPECT_EQ(read_record.input[2].content_hash, terrain_input.content_hash);
    EXPECT_TRUE(read_record.input[2].shape_hashes.empty());
    for (int column = 0; column < 4; ++column) {
        for (int row = 0; row < 4; ++row) {
            EXPECT_EQ(std::bit_cast<uint32_t>(read_record.input[2].root_from_node[column][row]), std::bit_cast<uint32_t>(terrain_input.root_from_node[column][row]));
        }
    }
    EXPECT_EQ(editor::write_navigation_mesh(*read_back, read_record), bytes);
}

TEST(Navigation, byte_form_keeps_the_terrain_slope_radius)
{
    Test_geometry geometry;
    geometry.add_floor(-10.0f, -10.0f, 10.0f, 10.0f, 0.0f);
    Navigation_build_settings settings{};
    settings.terrain_slope_radius = 0x1.333334p+0f;
    std::unique_ptr<Navigation_mesh> mesh = build(geometry, settings);
    ASSERT_TRUE(mesh);
    const std::vector<uint8_t>      bytes = editor::write_navigation_mesh(*mesh, editor::Navigation_build_record{});
    editor::Navigation_build_record record;
    std::string                     error;
    std::unique_ptr<Navigation_mesh> read_back = editor::read_navigation_mesh(bytes, record, error);
    ASSERT_TRUE(read_back) << error;
    EXPECT_EQ(std::bit_cast<uint32_t>(read_back->get_settings().terrain_slope_radius), std::bit_cast<uint32_t>(settings.terrain_slope_radius));
    EXPECT_EQ(editor::write_navigation_mesh(*read_back, record), bytes);
}

// The byte form of a floor of several tiles, one value of which a test changes.
class Changed_navigation
{
public:
    Changed_navigation()
    {
        Test_geometry geometry;
        geometry.add_floor(-15.0f, -15.0f, 15.0f, 15.0f, 0.0f);
        geometry.add_box({2.0f, 0.0f, 2.0f}, {4.0f, 2.0f, 5.0f});
        const std::unique_ptr<Navigation_mesh> mesh = build(geometry);
        editor::Navigation_build_record record;
        record.seeds.push_back(editor::Navigation_record_seed{.uid = "seed", .result = {.found = true, .polygon = 0}});
        bytes         = editor::write_navigation_mesh(*mesh, record);
        polygon_count = static_cast<uint32_t>(mesh->get_polygons().size());
        const int magic = DT_NAVMESH_MAGIC;
        const std::vector<uint8_t>::const_iterator tile = std::search(
            bytes.begin(), bytes.end(), reinterpret_cast<const uint8_t*>(&magic), reinterpret_cast<const uint8_t*>(&magic) + sizeof(magic)
        );
        tile_offset = static_cast<std::size_t>(tile - bytes.begin());
        std::memcpy(&header, bytes.data() + tile_offset, sizeof(header));
        polygons_offset         = tile_offset + sizeof(dtMeshHeader) + (static_cast<std::size_t>(header.vertCount) * 12);
        detail_meshes_offset    = polygons_offset + (static_cast<std::size_t>(header.polyCount) * sizeof(dtPoly)) + (static_cast<std::size_t>(header.maxLinkCount) * sizeof(dtLink));
        detail_triangles_offset = detail_meshes_offset + (static_cast<std::size_t>(header.detailMeshCount) * sizeof(dtPolyDetail)) + (static_cast<std::size_t>(header.detailVertCount) * 12);
        volume_nodes_offset     = detail_triangles_offset + (static_cast<std::size_t>(header.detailTriCount) * 4);
    }

    // The error of reading the bytes with one value changed; empty when they are read
    template <typename T>
    [[nodiscard]] auto read_with(const std::size_t offset, const T value) const -> std::string
    {
        std::vector<uint8_t> changed = bytes;
        std::memcpy(changed.data() + offset, &value, sizeof(T));
        editor::Navigation_build_record record;
        std::string                     error;
        return editor::read_navigation_mesh(changed, record, error) ? std::string{} : error;
    }

    std::vector<uint8_t> bytes;
    dtMeshHeader         header{};
    uint32_t             polygon_count          {0};
    std::size_t          tile_offset            {0};
    std::size_t          polygons_offset        {0};
    std::size_t          detail_meshes_offset   {0};
    std::size_t          detail_triangles_offset{0};
    std::size_t          volume_nodes_offset    {0};
};

TEST(Navigation, a_tile_with_a_value_out_of_range_is_refused)
{
    const Changed_navigation navigation;
    const dtMeshHeader&      header = navigation.header;
    const std::size_t        tile   = navigation.tile_offset;
    EXPECT_EQ(navigation.read_with(tile + offsetof(dtMeshHeader, x), header.x), "");

    const auto expect_refused = [](const std::string& error, const char* const part) {
        EXPECT_NE(error.find("tile 0: "), std::string::npos) << part << ": " << error;
        EXPECT_NE(error.find(part),       std::string::npos) << part << ": " << error;
    };
    expect_refused(navigation.read_with(tile + offsetof(dtMeshHeader, x),               -1),                         "outside the grid");
    expect_refused(navigation.read_with(tile + offsetof(dtMeshHeader, layer),           1),                          "outside the grid");
    expect_refused(navigation.read_with(tile + offsetof(dtMeshHeader, polyCount),       0),                          "0 polygons");
    expect_refused(navigation.read_with(tile + offsetof(dtMeshHeader, maxLinkCount),    0),                          "0 links");
    expect_refused(navigation.read_with(tile + offsetof(dtMeshHeader, offMeshConCount), 1),                          "1 off-mesh");
    expect_refused(navigation.read_with(tile + offsetof(dtMeshHeader, vertCount),       header.vertCount + 1),       "its counts need");
    expect_refused(navigation.read_with(tile + offsetof(dtMeshHeader, detailVertCount), header.detailVertCount + 1), "its counts need");
    expect_refused(navigation.read_with(tile + offsetof(dtMeshHeader, bvNodeCount),     header.bvNodeCount + 1),     "its counts need");
    expect_refused(navigation.read_with(tile + offsetof(dtMeshHeader, bmin),            std::numeric_limits<float>::quiet_NaN()), "bounds");
    expect_refused(navigation.read_with(tile + offsetof(dtMeshHeader, bvQuantFactor),   65535.0f),                   "more than 65534 steps");
    expect_refused(navigation.read_with(tile + sizeof(dtMeshHeader),                    std::numeric_limits<float>::infinity()),  "vertex is not finite");

    const std::size_t polygon = navigation.polygons_offset;
    expect_refused(navigation.read_with(polygon + offsetof(dtPoly, verts),       static_cast<unsigned short>(header.vertCount)),     "names vertex");
    expect_refused(navigation.read_with(polygon + offsetof(dtPoly, neis),        static_cast<unsigned short>(header.polyCount + 1)), "names neighbour");
    expect_refused(navigation.read_with(polygon + offsetof(dtPoly, neis),        static_cast<unsigned short>(DT_EXT_LINK | 8)),      "names neighbour");
    expect_refused(navigation.read_with(polygon + offsetof(dtPoly, vertCount),   static_cast<unsigned char>(7)),                     "with 7 vertices");
    expect_refused(navigation.read_with(polygon + offsetof(dtPoly, areaAndtype), static_cast<unsigned char>(DT_POLYTYPE_OFFMESH_CONNECTION << 6)), "of type 1");

    const std::size_t detail = navigation.detail_meshes_offset;
    expect_refused(navigation.read_with(detail + offsetof(dtPolyDetail, triBase),  static_cast<unsigned int>(header.detailTriCount)),      "detail mesh of polygon 0");
    expect_refused(navigation.read_with(detail + offsetof(dtPolyDetail, vertBase), static_cast<unsigned int>(header.detailVertCount + 1)), "detail mesh of polygon 0");
    expect_refused(navigation.read_with(detail + offsetof(dtPolyDetail, triCount), static_cast<unsigned char>(0)),                         "no boundary");
    expect_refused(navigation.read_with(navigation.detail_triangles_offset,        static_cast<unsigned char>(250)),                       "names vertex 250");

    const std::size_t node = navigation.volume_nodes_offset + offsetof(dtBVNode, i);
    expect_refused(navigation.read_with(node, header.polyCount),          "volume node 0");
    expect_refused(navigation.read_with(node, -(header.bvNodeCount + 1)), "volume node 0");
}

TEST(Navigation, settings_and_parameters_out_of_range_are_refused)
{
    const Changed_navigation navigation;
    const std::size_t        params_offset = navigation.tile_offset - sizeof(uint32_t) - sizeof(uint32_t) - sizeof(dtNavMeshParams);
    const float              nan           = std::numeric_limits<float>::quiet_NaN();
    EXPECT_NE(navigation.read_with(8, nan).find("settings: cell_size"), std::string::npos); // after the magic and the version
    EXPECT_NE(navigation.read_with(8, 0.0f).find("settings: cell_size"), std::string::npos);
    EXPECT_NE(navigation.read_with(params_offset + offsetof(dtNavMeshParams, orig),      nan).find("origin"), std::string::npos);
    EXPECT_NE(navigation.read_with(params_offset + offsetof(dtNavMeshParams, tileWidth), 0.0f).find("tiles of 0 x"), std::string::npos);
    EXPECT_NE(navigation.read_with(params_offset + offsetof(dtNavMeshParams, maxTiles),  0).find("tiles of at most 0"), std::string::npos);
    EXPECT_NE(navigation.read_with(params_offset + offsetof(dtNavMeshParams, maxTiles),  1 << 20).find("tiles of at most"), std::string::npos);
    EXPECT_NE(navigation.read_with(params_offset + offsetof(dtNavMeshParams, maxPolys),  -1).find("-1 polygons"), std::string::npos);

    // The found seed names a polygon of the mesh; the search is of its last bytes: point, empty reason, no input
    const std::size_t polygon_offset = navigation.bytes.size() - 4 - 4 - 12 - 4;
    EXPECT_EQ(navigation.read_with(polygon_offset, navigation.polygon_count - 1), "");
    EXPECT_NE(navigation.read_with(polygon_offset, navigation.polygon_count).find("a seed"), std::string::npos);
}

TEST(Navigation, build_settings_that_are_no_numbers_are_refused)
{
    Test_geometry geometry;
    geometry.add_floor(-10.0f, -10.0f, 10.0f, 10.0f, 0.0f);
    for (float Navigation_build_settings::* const member : {
        &Navigation_build_settings::cell_size, &Navigation_build_settings::agent_max_slope, &Navigation_build_settings::agent_radius,
        &Navigation_build_settings::region_min_size, &Navigation_build_settings::tile_size, &Navigation_build_settings::detail_sample_distance
    }) {
        Navigation_build_settings settings;
        settings.*member = std::numeric_limits<float>::quiet_NaN();
        tf::Executor executor{1};
        std::string  error;
        EXPECT_FALSE(editor::build_navigation_mesh(geometry.make_input(), settings, executor, {}, {}, error));
        EXPECT_FALSE(error.empty());
    }
}

TEST(Navigation, older_byte_form_version_is_refused)
{
    Test_geometry geometry;
    geometry.add_floor(-10.0f, -10.0f, 10.0f, 10.0f, 0.0f);
    std::unique_ptr<Navigation_mesh> mesh = build(geometry);
    ASSERT_TRUE(mesh);
    std::vector<uint8_t> bytes = editor::write_navigation_mesh(*mesh, editor::Navigation_build_record{});
    ASSERT_GE(bytes.size(), 8u);
    const uint32_t older_version = editor::c_navigation_mesh_format_version - 1;
    std::memcpy(bytes.data() + 4, &older_version, sizeof(older_version));
    editor::Navigation_build_record record;
    std::string                     error;
    EXPECT_FALSE(editor::read_navigation_mesh(bytes, record, error));
    EXPECT_NE(error.find("unsupported version " + std::to_string(older_version)), std::string::npos) << error;
}

TEST(Navigation, floor_100m_spans_tiles_and_floods_across_them)
{
    Test_geometry geometry;
    geometry.add_floor(-50.0f, -50.0f, 50.0f, 50.0f, 0.0f);
    const Navigation_build_settings settings{};
    std::unique_ptr<Navigation_mesh> mesh = build(geometry, settings);
    ASSERT_TRUE(mesh);
    EXPECT_EQ(mesh->get_tile_count(), 36u); // ceil(667 cells / 128) = 6 per side

    const std::vector<glm::vec3>        seeds{glm::vec3{-45.0f, 0.0f, -45.0f}};
    std::vector<Navigation_seed_result> results;
    ASSERT_TRUE(mesh->mark_reachable(seeds, settings.get_seed_search_half_extents(), results));
    const editor::Navigation_totals totals = mesh->get_totals();
    EXPECT_EQ(totals.reachable_polygon_count, totals.polygon_count);

    const double side      = eroded_side(100.0f, settings);
    const double tolerance = 4.0 * static_cast<double>(settings.cell_size);
    EXPECT_GE(totals.reachable_area, (side - tolerance) * (side - tolerance));
    EXPECT_LE(totals.reachable_area, (side + tolerance) * (side + tolerance));
}

TEST(Navigation, a_tile_higher_than_its_quantization_is_not_built)
{
    Test_geometry geometry;
    geometry.add_floor(-1.0f, -1.0f, 1.0f, 1.0f, 0.0f);
    geometry.add_floor(-1.0f, -1.0f, 1.0f, 1.0f, 6000.0f);
    Navigation_build_settings settings{};
    settings.cell_size    = 0.05f;
    settings.cell_height  = 1.0f;
    settings.agent_height = 4.0f;
    tf::Executor executor{2};
    std::string  error;
    std::unique_ptr<Navigation_mesh> mesh = editor::build_navigation_mesh(geometry.make_input(), settings, executor, {}, {}, error);
    EXPECT_FALSE(mesh);
    EXPECT_NE(error.find("raise cell_size"), std::string::npos) << error;
}

TEST(Navigation, empty_bounds_return_null_with_reason)
{
    Test_geometry geometry;
    geometry.add_floor(-10.0f, -10.0f, 10.0f, 10.0f, 0.0f);
    Navigation_build_settings settings{};
    settings.region_min = glm::vec3{5.0f, 0.0f, 5.0f};
    settings.region_max = glm::vec3{5.0f, 1.0f, 8.0f};
    tf::Executor executor{2};
    std::string  error;
    std::unique_ptr<Navigation_mesh> mesh = editor::build_navigation_mesh(geometry.make_input(), settings, executor, {}, {}, error);
    EXPECT_FALSE(mesh);
    EXPECT_NE(error.find("empty"), std::string::npos) << error;
}

namespace {

// Floor at y 0 (x -10..0), stairs of 10 steps of 0.2 m (treads 0.3 m) rising along +x, an upper floor at y 2
// (x 3..13), and a separate platform at y 0.9 (x 20..26) that no step reaches.
class Two_floors_and_platform
{
public:
    static constexpr float upper_y    = 2.0f;
    static constexpr float platform_y = 0.9f;

    Two_floors_and_platform()
    {
        Test_geometry geometry;
        geometry.add_floor(-10.0f, -3.0f, 0.0f, 3.0f, 0.0f);
        for (int i = 0; i < 10; ++i) {
            const float x0 = 0.3f * static_cast<float>(i);
            geometry.add_box({x0, 0.0f, -3.0f}, {x0 + 0.3f, 0.2f * static_cast<float>(i + 1), 3.0f});
        }
        geometry.add_box({3.0f, 0.0f, -3.0f}, {13.0f, upper_y, 3.0f});
        geometry.add_box({20.0f, 0.0f, -3.0f}, {26.0f, platform_y, 3.0f});
        mesh = build(geometry, settings);
        if (mesh) {
            const std::vector<glm::vec3>        seeds{glm::vec3{-5.0f, 0.0f, 0.0f}};
            std::vector<Navigation_seed_result> results;
            EXPECT_TRUE(mesh->mark_reachable(seeds, settings.get_seed_search_half_extents(), results));
        }
    }

    Navigation_build_settings        settings{};
    std::unique_ptr<Navigation_mesh> mesh;
};

} // anonymous namespace

TEST(Navigation, islands_of_two_floors_joined_by_stairs_and_a_separate_platform)
{
    Two_floors_and_platform level;
    ASSERT_TRUE(level.mesh);
    const std::span<const editor::Navigation_island> islands = level.mesh->get_islands();
    ASSERT_EQ(islands.size(), 2u);
    EXPECT_EQ(level.mesh->get_reachable_island_count(), 1u);
    const editor::Navigation_totals totals = level.mesh->get_totals();
    EXPECT_EQ(totals.island_count, 2u);
    EXPECT_EQ(totals.reachable_island_count, 1u);

    // Every polygon's island id matches its island's reachable flag, and the islands' counts and areas add up.
    std::size_t polygon_sum = 0;
    double      area_sum    = 0.0;
    for (const editor::Navigation_island& island : islands) {
        polygon_sum += island.polygon_count;
        area_sum    += island.area;
    }
    EXPECT_EQ(polygon_sum, totals.polygon_count);
    EXPECT_NEAR(area_sum, totals.total_area, 1.0e-3);
    for (const Navigation_polygon& polygon : level.mesh->get_polygons()) {
        ASSERT_LT(polygon.island, islands.size());
        EXPECT_EQ(polygon.reachable, islands[polygon.island].reachable);
    }

    // Recast lifts the surface by up to two cell heights plus the detail error.
    const float height_tolerance = (2.0f * level.settings.cell_height) + level.settings.detail_sample_max_error;
    const editor::Navigation_island& walkable = islands[0].reachable ? islands[0] : islands[1];
    const editor::Navigation_island& platform = islands[0].reachable ? islands[1] : islands[0];
    EXPECT_NEAR(walkable.bounds_min.y, 0.0f, height_tolerance);
    EXPECT_NEAR(walkable.bounds_max.y, Two_floors_and_platform::upper_y, height_tolerance);
    EXPECT_GT(walkable.bounds_max.x, 12.0f);
    EXPECT_NEAR(platform.bounds_min.y, Two_floors_and_platform::platform_y, height_tolerance);
    EXPECT_NEAR(platform.bounds_max.y, Two_floors_and_platform::platform_y, height_tolerance);
    EXPECT_GT(platform.point.x, 20.0f);
    EXPECT_LT(platform.point.x, 26.0f);
    EXPECT_GT(walkable.area, platform.area);

    // The flags follow clear_reachable() and set_reachable().
    level.mesh->clear_reachable();
    EXPECT_EQ(level.mesh->get_reachable_island_count(), 0u);
    std::vector<uint8_t> all(level.mesh->get_polygons().size(), uint8_t{1});
    level.mesh->set_reachable(all);
    EXPECT_EQ(level.mesh->get_reachable_island_count(), 2u);
}

TEST(Navigation, nearest_point_snaps_onto_the_floor_and_names_its_island)
{
    Two_floors_and_platform level;
    ASSERT_TRUE(level.mesh);
    const glm::vec3 half_extents = level.settings.get_seed_search_half_extents();

    const editor::Navigation_point_result floor = level.mesh->find_nearest_point({-5.0f, 0.7f, 1.0f}, half_extents);
    ASSERT_TRUE(floor.found);
    EXPECT_NEAR(floor.point.x, -5.0f, 1.0e-3f);
    EXPECT_NEAR(floor.point.z, 1.0f, 1.0e-3f);
    EXPECT_NEAR(floor.point.y, 0.0f, 0.2f);
    EXPECT_TRUE(floor.reachable);
    EXPECT_EQ(floor.island, level.mesh->get_polygons()[floor.polygon].island);

    const editor::Navigation_point_result platform = level.mesh->find_nearest_point({23.0f, 1.5f, 0.0f}, half_extents);
    ASSERT_TRUE(platform.found);
    EXPECT_NEAR(platform.point.y, Two_floors_and_platform::platform_y, 0.2f);
    EXPECT_FALSE(platform.reachable);
    EXPECT_NE(platform.island, floor.island);

    // The polygon reference maps back to the polygon index.
    uint32_t index = 0;
    ASSERT_TRUE(level.mesh->find_polygon_index(level.mesh->get_polygon_ref(platform.polygon), index));
    EXPECT_EQ(index, platform.polygon);

    EXPECT_FALSE(level.mesh->find_nearest_point({-5.0f, 20.0f, 0.0f}, half_extents).found);
}

TEST(Navigation, path_climbs_the_stairs_and_none_reaches_the_platform)
{
    Two_floors_and_platform level;
    ASSERT_TRUE(level.mesh);
    const glm::vec3 half_extents = level.settings.get_seed_search_half_extents();

    editor::Navigation_path_result path;
    level.mesh->find_path({-5.0f, 0.0f, 0.0f}, {8.0f, Two_floors_and_platform::upper_y, 0.0f}, half_extents, path);
    EXPECT_TRUE(path.found);
    EXPECT_TRUE(path.complete);
    EXPECT_EQ(path.failure, editor::Navigation_path_failure::none);
    ASSERT_GE(path.corners.size(), 2u);
    EXPECT_NEAR(path.corners.front().x, -5.0f, 1.0e-3f);
    EXPECT_NEAR(path.corners.back().x, 8.0f, 1.0e-3f);
    EXPECT_NEAR(path.corners.back().y, Two_floors_and_platform::upper_y, 0.2f);
    // At least the horizontal 13 m, at most a few meters more for the climb.
    EXPECT_GE(path.length, 13.0f);
    EXPECT_LE(path.length, 16.0f);

    level.mesh->find_path({-5.0f, 0.0f, 0.0f}, {23.0f, Two_floors_and_platform::platform_y, 0.0f}, half_extents, path);
    EXPECT_FALSE(path.found);
    EXPECT_FALSE(path.complete);
    EXPECT_EQ(path.failure, editor::Navigation_path_failure::different_islands);
    EXPECT_TRUE(path.start.found);
    EXPECT_TRUE(path.end.found);
    EXPECT_TRUE(path.corners.empty());

    level.mesh->find_path({-5.0f, 0.0f, 0.0f}, {50.0f, 0.0f, 0.0f}, half_extents, path);
    EXPECT_FALSE(path.found);
    EXPECT_EQ(path.failure, editor::Navigation_path_failure::no_end_polygon);
}

TEST(Navigation, read_back_mesh_keeps_islands_and_answers_queries)
{
    Two_floors_and_platform level;
    ASSERT_TRUE(level.mesh);
    const std::vector<uint8_t> bytes = editor::write_navigation_mesh(*level.mesh, editor::Navigation_build_record{});
    editor::Navigation_build_record record;
    std::string                     error;
    std::unique_ptr<Navigation_mesh> read_back = editor::read_navigation_mesh(bytes, record, error);
    ASSERT_TRUE(read_back) << error;
    EXPECT_EQ(read_back->get_islands().size(), 2u);
    EXPECT_EQ(read_back->get_reachable_island_count(), 1u);
    editor::Navigation_path_result path;
    read_back->find_path({-5.0f, 0.0f, 0.0f}, {8.0f, Two_floors_and_platform::upper_y, 0.0f}, level.settings.get_seed_search_half_extents(), path);
    EXPECT_TRUE(path.found);
    EXPECT_TRUE(path.complete);
}

namespace {

// Whether a polygon of the area whose detail triangles lie between y_min and y_max covers the xz point.
[[nodiscard]] auto covered_by(const Navigation_mesh& mesh, const Navigation_area area_type, const glm::vec2& p, const float y_min, const float y_max) -> bool
{
    const std::span<const glm::vec3> vertices = mesh.get_detail_triangle_vertices();
    for (const Navigation_polygon& polygon : mesh.get_polygons()) {
        if (polygon.area_type != area_type) {
            continue;
        }
        for (uint32_t t = 0; t < polygon.detail_triangle_count; ++t) {
            const std::size_t first = 3 * static_cast<std::size_t>(polygon.first_detail_triangle + t);
            const glm::vec3&  a     = vertices[first];
            if ((a.y >= y_min) && (a.y <= y_max) && point_in_triangle_xz(p, a, vertices[first + 1], vertices[first + 2])) {
                return true;
            }
        }
    }
    return false;
}

[[nodiscard]] auto area_of(const Navigation_mesh& mesh, const Navigation_area area_type) -> double
{
    double area = 0.0;
    for (const Navigation_polygon& polygon : mesh.get_polygons()) {
        if (polygon.area_type == area_type) {
            area += static_cast<double>(polygon.area);
        }
    }
    return area;
}

// A lower floor (x -10..0, y 0), a 60 degree ramp of 2 m rise along +x with the given area and an upper floor (y 2).
class Ramp_between_floors
{
public:
    static constexpr float height = 2.0f;

    explicit Ramp_between_floors(const Navigation_triangle_area ramp_area)
    {
        run = height / std::tan(glm::radians(60.0f));
        Test_geometry geometry;
        geometry.add_floor(-10.0f, -3.0f, 0.0f, 3.0f, 0.0f);
        const std::size_t ramp_triangle = geometry.get_triangle_count();
        geometry.add_quad({0.0f, 0.0f, -3.0f}, {0.0f, 0.0f, 3.0f}, {run, height, 3.0f}, {run, height, -3.0f});
        geometry.set_areas_from(ramp_triangle, ramp_area);
        const std::size_t upper_triangle = geometry.get_triangle_count();
        geometry.add_floor(run, -3.0f, run + 10.0f, 3.0f, height);
        geometry.set_areas_from(upper_triangle, Navigation_triangle_area::walkable);
        mesh = build(geometry, settings);
        if (mesh) {
            const std::vector<glm::vec3>        seeds{glm::vec3{-5.0f, 0.0f, 0.0f}};
            std::vector<Navigation_seed_result> results;
            EXPECT_TRUE(mesh->mark_reachable(seeds, settings.get_seed_search_half_extents(), results));
        }
    }

    [[nodiscard]] auto is_on_ramp(const uint32_t polygon) const -> bool
    {
        const glm::vec3 centroid = mesh->get_polygon_centroid(polygon);
        return (centroid.x > 0.0f) && (centroid.x < run) && (centroid.y > 0.3f) && (centroid.y < (height - 0.3f));
    }

    [[nodiscard]] auto is_on_upper_floor(const uint32_t polygon) const -> bool
    {
        const glm::vec3 centroid = mesh->get_polygon_centroid(polygon);
        return (std::abs(centroid.y - height) < 0.3f) && (centroid.x > (run + 1.0f));
    }

    float                            run{0.0f};
    Navigation_build_settings        settings{};
    std::unique_ptr<Navigation_mesh> mesh;
};

// A 20 m floor whose 2 m square patch at x 2..4, z -1..1 has the given area.
[[nodiscard]] auto build_floor_with_patch(const Navigation_triangle_area patch_area) -> std::unique_ptr<Navigation_mesh>
{
    Test_geometry geometry;
    geometry.add_floor(-10.0f, -10.0f,  2.0f, 10.0f, 0.0f);
    geometry.add_floor(  4.0f, -10.0f, 10.0f, 10.0f, 0.0f);
    geometry.add_floor(  2.0f, -10.0f,  4.0f, -1.0f, 0.0f);
    geometry.add_floor(  2.0f,   1.0f,  4.0f, 10.0f, 0.0f);
    const std::size_t patch_triangle = geometry.get_triangle_count();
    geometry.add_floor(  2.0f,  -1.0f,  4.0f,  1.0f, 0.0f);
    geometry.set_areas_from(patch_triangle, patch_area);
    std::unique_ptr<Navigation_mesh> mesh = build(geometry);
    if (mesh) {
        const std::vector<glm::vec3>        seeds{glm::vec3{-8.0f, 0.0f, -8.0f}};
        std::vector<Navigation_seed_result> results;
        EXPECT_TRUE(mesh->mark_reachable(seeds, Navigation_build_settings{}.get_seed_search_half_extents(), results));
    }
    return mesh;
}

} // anonymous namespace

TEST(Navigation, steep_ramp_between_floors_joins_neither_island)
{
    Ramp_between_floors level{Navigation_triangle_area::steep};
    ASSERT_TRUE(level.mesh);
    std::size_t ramp_steep    = 0;
    std::size_t ramp_walkable = 0;
    std::size_t upper         = 0;
    std::size_t upper_reached = 0;
    const std::span<const Navigation_polygon> polygons = level.mesh->get_polygons();
    for (uint32_t i = 0, end = static_cast<uint32_t>(polygons.size()); i < end; ++i) {
        const Navigation_polygon& polygon = polygons[i];
        if (polygon.area_type == Navigation_area::steep) {
            EXPECT_EQ(polygon.island, editor::c_navigation_no_island);
            EXPECT_FALSE(polygon.reachable);
        } else {
            ASSERT_LT(polygon.island, level.mesh->get_islands().size());
        }
        if (level.is_on_ramp(i)) {
            ramp_steep    += (polygon.area_type == Navigation_area::steep)    ? 1 : 0;
            ramp_walkable += (polygon.area_type == Navigation_area::walkable) ? 1 : 0;
        }
        if (level.is_on_upper_floor(i)) {
            ++upper;
            upper_reached += polygon.reachable ? 1 : 0;
        }
    }
    EXPECT_GT(ramp_steep, 0u);
    EXPECT_EQ(ramp_walkable, 0u);
    EXPECT_GT(upper, 0u);
    EXPECT_EQ(upper_reached, 0u);
    EXPECT_EQ(level.mesh->get_islands().size(), 2u);
    EXPECT_EQ(level.mesh->get_reachable_island_count(), 1u);
    EXPECT_GT(area_of(*level.mesh, Navigation_area::steep), 0.5 * 6.0 * 2.0); // about 6 m by 2.3 m of slope
    EXPECT_NEAR(level.mesh->get_totals().total_area, area_of(*level.mesh, Navigation_area::walkable), 1.0e-3);

    // The queries see walkable polygons only.
    const glm::vec3 ramp_middle{0.5f * level.run, 0.5f * Ramp_between_floors::height, 0.0f};
    EXPECT_FALSE(level.mesh->find_nearest_point(ramp_middle, glm::vec3{0.2f, 0.3f, 0.2f}).found);
    editor::Navigation_path_result path;
    level.mesh->find_path({-5.0f, 0.0f, 0.0f}, {level.run + 5.0f, Ramp_between_floors::height, 0.0f}, level.settings.get_seed_search_half_extents(), path);
    EXPECT_FALSE(path.found);
    EXPECT_EQ(path.failure, editor::Navigation_path_failure::different_islands);
}

TEST(Navigation, forced_walkable_ramp_of_60_degrees_joins_the_floors)
{
    Ramp_between_floors level{Navigation_triangle_area::forced_walkable};
    ASSERT_TRUE(level.mesh);
    std::size_t upper         = 0;
    std::size_t upper_reached = 0;
    const std::span<const Navigation_polygon> polygons = level.mesh->get_polygons();
    for (uint32_t i = 0, end = static_cast<uint32_t>(polygons.size()); i < end; ++i) {
        EXPECT_EQ(polygons[i].area_type, Navigation_area::walkable);
        if (level.is_on_upper_floor(i)) {
            ++upper;
            upper_reached += polygons[i].reachable ? 1 : 0;
        }
    }
    // The ramp's polygons merge with the floors', so its middle is checked by cover.
    EXPECT_TRUE(covered_by(*level.mesh, Navigation_area::walkable, {0.5f * level.run, 0.0f}, -0.5f, Ramp_between_floors::height + 0.5f));
    EXPECT_GT(upper, 0u);
    EXPECT_EQ(upper_reached, upper);
    EXPECT_EQ(level.mesh->get_islands().size(), 1u);

    editor::Navigation_path_result path;
    level.mesh->find_path({-5.0f, 0.0f, 0.0f}, {level.run + 5.0f, Ramp_between_floors::height, 0.0f}, level.settings.get_seed_search_half_extents(), path);
    EXPECT_TRUE(path.found);
    EXPECT_TRUE(path.complete);
}

TEST(Navigation, blocked_patch_has_the_agent_radius_margin_and_steep_patch_none)
{
    std::unique_ptr<Navigation_mesh> blocked = build_floor_with_patch(Navigation_triangle_area::blocked);
    std::unique_ptr<Navigation_mesh> steep   = build_floor_with_patch(Navigation_triangle_area::steep);
    ASSERT_TRUE(blocked);
    ASSERT_TRUE(steep);

    // 0.1 m from the patch's edge, inside the 0.3 m agent radius; 0.6 m out both are walkable.
    for (const glm::vec2 near_edge : {glm::vec2{1.9f, 0.0f}, glm::vec2{4.1f, 0.0f}, glm::vec2{3.0f, 1.1f}, glm::vec2{3.0f, -1.1f}}) {
        EXPECT_FALSE(covered_by(*blocked, Navigation_area::walkable, near_edge, -0.5f, 0.5f)) << near_edge.x << ", " << near_edge.y;
        EXPECT_TRUE (covered_by(*steep,   Navigation_area::walkable, near_edge, -0.5f, 0.5f)) << near_edge.x << ", " << near_edge.y;
    }
    EXPECT_TRUE(covered_by(*blocked, Navigation_area::walkable, {1.4f, 0.0f}, -0.5f, 0.5f));
    EXPECT_TRUE(covered_by(*steep,   Navigation_area::steep,    {3.0f, 0.0f}, -0.5f, 0.5f));
    EXPECT_FALSE(covered_by(*blocked, Navigation_area::steep,   {3.0f, 0.0f}, -0.5f, 0.5f));
    EXPECT_FALSE(covered_by(*steep,   Navigation_area::walkable, {3.0f, 0.0f}, -0.5f, 0.5f));

    // The steep patch is not eroded; the blocked one takes about its 8 m perimeter times the radius more.
    EXPECT_NEAR(area_of(*steep, Navigation_area::steep), 4.0, 0.7);
    EXPECT_EQ(area_of(*blocked, Navigation_area::steep), 0.0);
    const double margin = area_of(*steep, Navigation_area::walkable) - area_of(*blocked, Navigation_area::walkable);
    EXPECT_GT(margin, 1.5);
    EXPECT_LT(margin, 4.0);
    EXPECT_EQ(steep->get_totals().reachable_polygon_count, steep->get_totals().polygon_count);
}

TEST(Navigation, wall_without_triangle_areas_gives_no_steep_polygon)
{
    Test_geometry geometry;
    geometry.add_floor(-10.0f, -10.0f, 10.0f, 10.0f, 0.0f);
    geometry.add_box({-1.0f, 0.0f, -5.0f}, {1.0f, 3.0f, 5.0f});
    const float run = 2.0f / std::tan(glm::radians(60.0f));
    geometry.add_quad({4.0f, 0.0f, -3.0f}, {4.0f, 0.0f, 3.0f}, {4.0f + run, 2.0f, 3.0f}, {4.0f + run, 2.0f, -3.0f});
    std::unique_ptr<Navigation_mesh> mesh = build(geometry);
    ASSERT_TRUE(mesh);
    EXPECT_GT(mesh->get_polygons().size(), 0u);
    for (const Navigation_polygon& polygon : mesh->get_polygons()) {
        EXPECT_EQ(polygon.area_type, Navigation_area::walkable);
    }
}

TEST(Navigation, byte_form_round_trip_keeps_the_areas)
{
    Ramp_between_floors level{Navigation_triangle_area::steep};
    ASSERT_TRUE(level.mesh);
    const std::vector<uint8_t> bytes = editor::write_navigation_mesh(*level.mesh, editor::Navigation_build_record{});
    editor::Navigation_build_record record;
    std::string                     error;
    std::unique_ptr<Navigation_mesh> read_back = editor::read_navigation_mesh(bytes, record, error);
    ASSERT_TRUE(read_back) << error;
    const std::span<const Navigation_polygon> expected = level.mesh->get_polygons();
    const std::span<const Navigation_polygon> actual   = read_back->get_polygons();
    ASSERT_EQ(actual.size(), expected.size());
    std::size_t steep_count = 0;
    for (std::size_t i = 0; i < actual.size(); ++i) {
        EXPECT_EQ(actual[i].area_type, expected[i].area_type);
        EXPECT_EQ(actual[i].island,    expected[i].island);
        EXPECT_EQ(actual[i].reachable, expected[i].reachable);
        steep_count += (actual[i].area_type == Navigation_area::steep) ? 1 : 0;
    }
    EXPECT_GT(steep_count, 0u);
    EXPECT_EQ(read_back->get_totals().steep_polygon_count, steep_count);
    EXPECT_GT(read_back->get_totals().steep_area, 0.0);
    EXPECT_EQ(read_back->get_totals().polygon_count, actual.size() - steep_count);
    EXPECT_EQ(read_back->get_islands().size(), 2u);
    const glm::vec3 ramp_middle{0.5f * level.run, 0.5f * Ramp_between_floors::height, 0.0f};
    EXPECT_FALSE(read_back->find_nearest_point(ramp_middle, glm::vec3{0.2f, 0.3f, 0.2f}).found);
    EXPECT_EQ(editor::write_navigation_mesh(*read_back, record), bytes);
}

namespace {

// A 40 m floor of 9 x 9 tiles of 4.8 m (a tile border at x -0.8), flooded from a seed at (-15, 0, 0). A polygon lies in
// one tile, so a blocked strip along a tile border leaves the polygons of the tiles beside it apart.
class Painted_floor
{
public:
    static constexpr float tile_border_x = -0.8f; // -20 + four 4.8 m tiles

    Painted_floor()
    {
        settings.tile_size = 4.8f;
        Test_geometry geometry;
        geometry.add_floor(-20.0f, -20.0f, 20.0f, 20.0f, 0.0f);
        mesh = build(geometry, settings);
        if (mesh) {
            flood();
        }
    }

    void flood()
    {
        EXPECT_TRUE(mesh->mark_reachable(seeds, settings.get_seed_search_half_extents(), results));
    }

    // Paints the polygons within the radius of the points, then the islands and the flood; the count changed.
    auto paint(const std::vector<glm::vec3>& points, const float radius, const Navigation_area area) -> std::size_t
    {
        std::size_t           changed = 0;
        std::vector<uint32_t> polygons;
        for (const glm::vec3& point : points) {
            mesh->find_polygons_in_radius(point, radius, polygons);
            for (const uint32_t polygon : polygons) {
                changed += mesh->set_polygon_area(polygon, area) ? 1 : 0;
            }
        }
        mesh->update_islands();
        static_cast<void>(mesh->mark_reachable(seeds, settings.get_seed_search_half_extents(), results));
        return changed;
    }

    [[nodiscard]] static auto strip_points() -> std::vector<glm::vec3>
    {
        std::vector<glm::vec3> points;
        for (float z = -20.0f; z <= 20.0f; z += 0.25f) {
            points.push_back(glm::vec3{tile_border_x, 0.0f, z});
        }
        return points;
    }

    Navigation_build_settings           settings{};
    std::vector<glm::vec3>              seeds{glm::vec3{-15.0f, 0.0f, 0.0f}};
    std::vector<Navigation_seed_result> results;
    std::unique_ptr<Navigation_mesh>    mesh;
};

[[nodiscard]] auto get_flags(const Navigation_mesh& mesh, const uint32_t polygon) -> uint16_t
{
    unsigned short flags = 0;
    EXPECT_FALSE(dtStatusFailed(mesh.get_detour_nav_mesh()->getPolyFlags(static_cast<dtPolyRef>(mesh.get_polygon_ref(polygon)), &flags)));
    return flags;
}

} // anonymous namespace

TEST(Navigation, paint_radius_zero_finds_the_polygon_under_the_point_only)
{
    Painted_floor level;
    ASSERT_TRUE(level.mesh);
    std::vector<uint32_t> polygons;
    level.mesh->find_polygons_in_radius({-10.0f, 0.0f, 3.0f}, 0.0f, polygons);
    ASSERT_EQ(polygons.size(), 1u);
    EXPECT_TRUE(covered(*level.mesh, {-10.0f, 3.0f}, -0.5f, 0.5f));
    std::vector<uint32_t> wider;
    level.mesh->find_polygons_in_radius({-10.0f, 0.0f, 3.0f}, 15.0f, wider);
    EXPECT_GT(wider.size(), polygons.size());
    EXPECT_TRUE(std::find(wider.begin(), wider.end(), polygons.front()) != wider.end());
    // Out of the vertical reach (agent_max_climb + cell_height at radius 0): nothing.
    level.mesh->find_polygons_in_radius({-10.0f, 1.0f, 3.0f}, 0.0f, polygons);
    EXPECT_TRUE(polygons.empty());
}

TEST(Navigation, painted_blocked_polygon_leaves_the_reachable_set_and_moves_its_area)
{
    Painted_floor level;
    ASSERT_TRUE(level.mesh);
    const editor::Navigation_totals before = level.mesh->get_totals();
    EXPECT_EQ(before.reachable_polygon_count, before.polygon_count);
    std::vector<uint32_t> under;
    level.mesh->find_polygons_in_radius({10.0f, 0.0f, 10.0f}, 0.0f, under);
    ASSERT_EQ(under.size(), 1u);
    const uint32_t polygon = under.front();
    const float    area    = level.mesh->get_polygons()[polygon].area;

    EXPECT_EQ(level.paint({{10.0f, 0.0f, 10.0f}}, 0.0f, Navigation_area::blocked), 1u);
    EXPECT_EQ(level.paint({{10.0f, 0.0f, 10.0f}}, 0.0f, Navigation_area::blocked), 0u); // already blocked
    const Navigation_polygon& painted = level.mesh->get_polygons()[polygon];
    EXPECT_EQ(painted.area_type, Navigation_area::blocked);
    EXPECT_EQ(painted.island, editor::c_navigation_no_island);
    EXPECT_FALSE(painted.reachable);
    EXPECT_EQ(get_flags(*level.mesh, polygon), editor::c_navigation_flag_blocked);
    const editor::Navigation_totals after = level.mesh->get_totals();
    EXPECT_EQ(after.blocked_polygon_count, 1u);
    EXPECT_NEAR(after.blocked_area, static_cast<double>(area), 1.0e-6);
    EXPECT_EQ(after.polygon_count, before.polygon_count - 1);
    EXPECT_NEAR(after.total_area, before.total_area - static_cast<double>(area), 1.0e-3);
    EXPECT_LE(after.reachable_area, before.reachable_area - static_cast<double>(area) + 1.0e-3);
    // No query finds it: the nearest walkable point of a position over it lies on another polygon.
    const editor::Navigation_point_result nearest = level.mesh->find_nearest_point({10.0f, 0.0f, 10.0f}, glm::vec3{20.0f, 1.0f, 20.0f});
    ASSERT_TRUE(nearest.found);
    EXPECT_NE(nearest.polygon, polygon);
    // The paint query still finds it, and painting it walkable gives the first totals back.
    level.mesh->find_polygons_in_radius({10.0f, 0.0f, 10.0f}, 0.0f, under);
    ASSERT_EQ(under.size(), 1u);
    EXPECT_EQ(level.paint({{10.0f, 0.0f, 10.0f}}, 0.0f, Navigation_area::walkable), 1u);
    const editor::Navigation_totals restored = level.mesh->get_totals();
    EXPECT_EQ(restored.polygon_count, before.polygon_count);
    EXPECT_EQ(restored.reachable_polygon_count, before.reachable_polygon_count);
    EXPECT_EQ(restored.blocked_polygon_count, 0u);
    EXPECT_NEAR(restored.reachable_area, before.reachable_area, 1.0e-6);
    EXPECT_EQ(get_flags(*level.mesh, polygon), editor::c_navigation_flag_walkable);
}

TEST(Navigation, painted_blocked_strip_splits_the_floor_and_painting_it_back_restores_it)
{
    Painted_floor level;
    ASSERT_TRUE(level.mesh);
    const editor::Navigation_totals before = level.mesh->get_totals();
    ASSERT_EQ(before.island_count, 1u);

    EXPECT_GT(level.paint(Painted_floor::strip_points(), 0.1f, Navigation_area::blocked), 0u);
    const editor::Navigation_totals split = level.mesh->get_totals();
    EXPECT_GE(split.island_count, 2u);
    EXPECT_EQ(split.reachable_island_count, 1u);
    EXPECT_LT(split.reachable_area, split.total_area);
    const glm::vec3 extents{1.0f, 1.0f, 1.0f};
    EXPECT_TRUE (level.mesh->find_nearest_point({-15.0f, 0.0f, 0.0f}, extents).reachable);
    const editor::Navigation_point_result far_side = level.mesh->find_nearest_point({15.0f, 0.0f, 0.0f}, extents);
    ASSERT_TRUE(far_side.found);
    EXPECT_FALSE(far_side.reachable);
    editor::Navigation_path_result path;
    level.mesh->find_path({-15.0f, 0.0f, 0.0f}, {15.0f, 0.0f, 0.0f}, extents, path);
    EXPECT_FALSE(path.found);
    EXPECT_EQ(path.failure, editor::Navigation_path_failure::different_islands);

    EXPECT_GT(level.paint(Painted_floor::strip_points(), 0.1f, Navigation_area::walkable), 0u);
    const editor::Navigation_totals restored = level.mesh->get_totals();
    EXPECT_EQ(restored.island_count, before.island_count);
    EXPECT_EQ(restored.reachable_polygon_count, before.reachable_polygon_count);
    EXPECT_NEAR(restored.reachable_area, before.reachable_area, 1.0e-6);
    EXPECT_EQ(restored.blocked_polygon_count, 0u);
}

TEST(Navigation, painted_steep_ramp_made_walkable_joins_the_flood_through_its_links)
{
    Ramp_between_floors level{Navigation_triangle_area::steep};
    ASSERT_TRUE(level.mesh);
    ASSERT_EQ(level.mesh->get_islands().size(), 2u);
    std::vector<uint32_t> steep;
    for (uint32_t i = 0, end = static_cast<uint32_t>(level.mesh->get_polygons().size()); i < end; ++i) {
        if (level.mesh->get_polygons()[i].area_type == Navigation_area::steep) {
            steep.push_back(i);
        }
    }
    ASSERT_FALSE(steep.empty());
    for (const uint32_t polygon : steep) {
        EXPECT_TRUE(level.mesh->set_polygon_area(polygon, Navigation_area::walkable));
    }
    level.mesh->update_islands();
    const std::vector<glm::vec3>        seeds{glm::vec3{-5.0f, 0.0f, 0.0f}};
    std::vector<Navigation_seed_result> results;
    EXPECT_TRUE(level.mesh->mark_reachable(seeds, level.settings.get_seed_search_half_extents(), results));
    EXPECT_EQ(level.mesh->get_islands().size(), 1u);
    const editor::Navigation_totals totals = level.mesh->get_totals();
    EXPECT_EQ(totals.steep_polygon_count, 0u);
    EXPECT_EQ(totals.reachable_polygon_count, totals.polygon_count);
    editor::Navigation_path_result path;
    level.mesh->find_path({-5.0f, 0.0f, 0.0f}, {level.run + 5.0f, Ramp_between_floors::height, 0.0f}, level.settings.get_seed_search_half_extents(), path);
    EXPECT_TRUE(path.found);
    EXPECT_TRUE(path.complete);

    // Painted steep again: the floors are apart, and the steep polygons are counted as such.
    for (const uint32_t polygon : steep) {
        EXPECT_TRUE(level.mesh->set_polygon_area(polygon, Navigation_area::steep));
        EXPECT_EQ(get_flags(*level.mesh, polygon), editor::c_navigation_flag_steep);
    }
    level.mesh->update_islands();
    EXPECT_TRUE(level.mesh->mark_reachable(seeds, level.settings.get_seed_search_half_extents(), results));
    EXPECT_EQ(level.mesh->get_islands().size(), 2u);
    EXPECT_EQ(level.mesh->get_totals().steep_polygon_count, steep.size());
}

TEST(Navigation, byte_form_round_trip_keeps_painted_blocked_polygons)
{
    Painted_floor level;
    ASSERT_TRUE(level.mesh);
    ASSERT_GT(level.paint(Painted_floor::strip_points(), 0.1f, Navigation_area::blocked), 0u);
    ASSERT_GT(level.paint({{10.0f, 0.0f, 10.0f}}, 0.0f, Navigation_area::steep), 0u);
    const std::vector<uint8_t> bytes = editor::write_navigation_mesh(*level.mesh, editor::Navigation_build_record{});
    editor::Navigation_build_record  record;
    std::string                      error;
    std::unique_ptr<Navigation_mesh> read_back = editor::read_navigation_mesh(bytes, record, error);
    ASSERT_TRUE(read_back) << error;
    const std::span<const Navigation_polygon> expected = level.mesh->get_polygons();
    const std::span<const Navigation_polygon> actual   = read_back->get_polygons();
    ASSERT_EQ(actual.size(), expected.size());
    for (uint32_t i = 0; i < actual.size(); ++i) {
        EXPECT_EQ(actual[i].area_type, expected[i].area_type);
        EXPECT_EQ(actual[i].island,    expected[i].island);
        EXPECT_EQ(actual[i].reachable, expected[i].reachable);
        EXPECT_EQ(get_flags(*read_back, i), get_flags(*level.mesh, i));
    }
    const editor::Navigation_totals expected_totals = level.mesh->get_totals();
    const editor::Navigation_totals actual_totals   = read_back->get_totals();
    EXPECT_GT(actual_totals.blocked_polygon_count, 0u);
    EXPECT_EQ(actual_totals.blocked_polygon_count, expected_totals.blocked_polygon_count);
    EXPECT_EQ(actual_totals.blocked_area,          expected_totals.blocked_area);
    EXPECT_EQ(actual_totals.steep_polygon_count,   expected_totals.steep_polygon_count);
    EXPECT_EQ(actual_totals.island_count,          expected_totals.island_count);
    EXPECT_EQ(actual_totals.reachable_area,        expected_totals.reachable_area);
    EXPECT_EQ(editor::write_navigation_mesh(*read_back, record), bytes);
}

namespace {

enum class Span_tops : unsigned int
{
    not_kept = 0,
    kept
};

// A 6 m floor (x -6..0, z -3..3, y 0) with a blocked 2 m patch (x -4..-2, z -1..1) and a steep 30 degree ramp of
// 1.5 m rise along +x from its edge, built with 2.4 m tiles.
class Floor_with_span_tops
{
public:
    static constexpr float height = 1.5f;

    explicit Floor_with_span_tops(const Span_tops span_tops)
    {
        run = height / std::tan(glm::radians(30.0f));
        Test_geometry geometry;
        geometry.add_floor(-6.0f, -3.0f, -4.0f,  3.0f, 0.0f);
        geometry.add_floor(-2.0f, -3.0f,  0.0f,  3.0f, 0.0f);
        geometry.add_floor(-4.0f, -3.0f, -2.0f, -1.0f, 0.0f);
        geometry.add_floor(-4.0f,  1.0f, -2.0f,  3.0f, 0.0f);
        const std::size_t patch_triangle = geometry.get_triangle_count();
        geometry.add_floor(-4.0f, -1.0f, -2.0f,  1.0f, 0.0f);
        geometry.set_areas_from(patch_triangle, Navigation_triangle_area::blocked);
        const std::size_t ramp_triangle = geometry.get_triangle_count();
        geometry.add_quad({0.0f, 0.0f, -3.0f}, {0.0f, 0.0f, 3.0f}, {run, height, 3.0f}, {run, height, -3.0f});
        geometry.set_areas_from(ramp_triangle, Navigation_triangle_area::steep);
        settings.tile_size      = 2.4f;
        settings.keep_span_tops = (span_tops == Span_tops::kept);
        mesh = build(geometry, settings);
    }

    float                            run{0.0f};
    Navigation_build_settings        settings{};
    std::unique_ptr<Navigation_mesh> mesh;
};

[[nodiscard]] auto make_span_key(const int32_t x, const int32_t z, const uint16_t top, const editor::Navigation_span_area area) -> std::tuple<int32_t, int32_t, uint16_t, uint8_t>
{
    return std::tuple<int32_t, int32_t, uint16_t, uint8_t>{x, z, top, static_cast<uint8_t>(area)};
}

} // anonymous namespace

TEST(Navigation, kept_span_tops_lie_on_the_floor_and_the_ramp_with_their_areas)
{
    using editor::Navigation_span_area;
    using editor::Navigation_span_top;
    Floor_with_span_tops level{Span_tops::kept};
    ASSERT_TRUE(level.mesh);
    const editor::Navigation_span_tops* const span_tops = level.mesh->get_span_tops();
    ASSERT_NE(span_tops, nullptr);
    EXPECT_GT(span_tops->tiles.size(), 4u);
    const float cs = span_tops->cell_size;
    const float ch = span_tops->cell_height;

    std::size_t span_count = 0;
    std::array<std::size_t, editor::c_navigation_span_area_count> area_counts{};
    std::set<std::pair<int32_t, int32_t>> columns;
    std::size_t floor_tops       = 0;
    std::size_t floor_walkable   = 0;
    std::size_t floor_other      = 0;
    std::size_t ramp_tops        = 0;
    std::size_t ramp_steep       = 0;
    std::size_t patch_tops       = 0;
    std::size_t patch_none       = 0;
    int32_t     outer_x          = std::numeric_limits<int32_t>::max();
    Navigation_span_area outer_area{Navigation_span_area::walkable};
    span_tops->for_each_span([&](const Navigation_span_top& top) {
        ++span_count;
        ++area_counts[static_cast<std::size_t>(top.area)];
        columns.insert({top.x, top.z});
        const float x_center = span_tops->origin.x + ((static_cast<float>(top.x) + 0.5f) * cs);
        const float z_center = span_tops->origin.z + ((static_cast<float>(top.z) + 0.5f) * cs);
        const float top_y    = span_tops->get_top_y(top.top);
        // Recast's span top is the highest surface point of the column rounded up to a cell height.
        if ((x_center < -0.3f) && (std::abs(z_center) < 2.7f)) {
            ++floor_tops;
            EXPECT_GE(top_y, -1.0e-3f);
            EXPECT_LE(top_y, ch + 1.0e-3f);
            const bool in_patch = (x_center > -3.7f) && (x_center < -2.3f) && (std::abs(z_center) < 0.7f);
            const bool on_floor = (x_center > -5.6f) && (x_center < -4.4f);
            patch_tops     += in_patch ? 1 : 0;
            patch_none     += (in_patch && (top.area == Navigation_span_area::none)) ? 1 : 0;
            floor_walkable += (on_floor && (top.area == Navigation_span_area::walkable)) ? 1 : 0;
            floor_other    += (on_floor && (top.area != Navigation_span_area::walkable)) ? 1 : 0;
        }
        if ((x_center > 0.3f) && (x_center < (level.run - 0.3f)) && (std::abs(z_center) < 2.7f)) {
            ++ramp_tops;
            const float x_max       = span_tops->origin.x + (static_cast<float>(top.x + 1) * cs);
            const float surface_max = std::tan(glm::radians(30.0f)) * std::min(x_max, level.run);
            EXPECT_GE(top_y, surface_max - 1.0e-3f) << x_center;
            EXPECT_LE(top_y, surface_max + ch + 1.0e-3f) << x_center;
            ramp_steep += (top.area == Navigation_span_area::steep) ? 1 : 0;
        }
        if ((std::abs(z_center) < 0.1f) && (top.x < outer_x)) {
            outer_x    = top.x;
            outer_area = top.area;
        }
    });
    EXPECT_EQ(span_count, span_tops->span_count);
    EXPECT_EQ(area_counts, span_tops->area_counts);
    // One surface per column, and no column twice: the tiles leave their border columns out.
    EXPECT_EQ(columns.size(), span_count);
    EXPECT_GT(floor_tops, 1300u); // 38 by 36 columns
    EXPECT_GT(floor_walkable, 280u); // 8 by 36
    EXPECT_EQ(floor_other, 0u);
    EXPECT_GT(patch_tops, 50u);
    EXPECT_EQ(patch_none, patch_tops);
    EXPECT_GT(ramp_tops, 300u);
    EXPECT_EQ(ramp_steep, ramp_tops); // the ledge filter keeps the steep area
    EXPECT_EQ(outer_area, Navigation_span_area::none); // the floor's outer edge is a ledge
    EXPECT_GT(span_tops->area_counts[static_cast<std::size_t>(Navigation_span_area::walkable)], 0u);
    EXPECT_GT(span_tops->area_counts[static_cast<std::size_t>(Navigation_span_area::steep)], 0u);
    EXPECT_GT(span_tops->area_counts[static_cast<std::size_t>(Navigation_span_area::none)], 0u);
    // Two bytes a span and a bit a column, besides the tile records.
    const std::size_t columns_per_tile = static_cast<std::size_t>(span_tops->tile_size * span_tops->tile_size);
    EXPECT_LE(span_tops->get_byte_count(), sizeof(editor::Navigation_span_tops) + (span_tops->tiles.size() * (sizeof(editor::Navigation_span_tile) + (columns_per_tile / 8))) + (2 * span_count));
}

TEST(Navigation, build_without_keep_span_tops_keeps_none_and_the_mesh_is_the_same)
{
    Floor_with_span_tops with   {Span_tops::kept};
    Floor_with_span_tops without{Span_tops::not_kept};
    ASSERT_TRUE(with.mesh);
    ASSERT_TRUE(without.mesh);
    EXPECT_NE(with.mesh->get_span_tops(), nullptr);
    EXPECT_EQ(without.mesh->get_span_tops(), nullptr);
    EXPECT_EQ(editor::write_navigation_mesh(*with.mesh, editor::Navigation_build_record{}), editor::write_navigation_mesh(*without.mesh, editor::Navigation_build_record{}));

    // The byte form holds no span tops: a read mesh has none.
    std::string                      error;
    editor::Navigation_build_record  record;
    std::unique_ptr<Navigation_mesh> read_back = editor::read_navigation_mesh(editor::write_navigation_mesh(*with.mesh, editor::Navigation_build_record{}), record, error);
    ASSERT_TRUE(read_back) << error;
    EXPECT_EQ(read_back->get_span_tops(), nullptr);
    EXPECT_FALSE(read_back->get_settings().keep_span_tops);
}

TEST(Navigation, span_rectangles_cover_every_span_top_once)
{
    using editor::Navigation_span_rectangle;
    Floor_with_span_tops level{Span_tops::kept};
    ASSERT_TRUE(level.mesh);
    const editor::Navigation_span_tops* const span_tops = level.mesh->get_span_tops();
    ASSERT_NE(span_tops, nullptr);
    std::vector<std::tuple<int32_t, int32_t, uint16_t, uint8_t>> expected;
    span_tops->for_each_span([&expected](const editor::Navigation_span_top& top) {
        expected.push_back(make_span_key(top.x, top.z, top.top, top.area));
    });
    std::vector<Navigation_span_rectangle> rectangles;
    editor::make_navigation_span_rectangles(*span_tops, rectangles);
    std::vector<std::tuple<int32_t, int32_t, uint16_t, uint8_t>> covered;
    for (const Navigation_span_rectangle& rectangle : rectangles) {
        ASSERT_LE(rectangle.x0, rectangle.x1);
        ASSERT_LE(rectangle.z0, rectangle.z1);
        for (int32_t z = rectangle.z0; z <= rectangle.z1; ++z) {
            for (int32_t x = rectangle.x0; x <= rectangle.x1; ++x) {
                covered.push_back(make_span_key(x, z, rectangle.top, rectangle.area));
            }
        }
    }
    std::sort(expected.begin(), expected.end());
    std::sort(covered.begin(), covered.end());
    EXPECT_EQ(covered, expected);
    // The floor merges: far fewer rectangles than span tops.
    EXPECT_LT(rectangles.size() * 4, expected.size());
}
