#include "region_test_tools.hpp"

#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/region_triangulate.hpp"

#include <geogram/basic/numeric.h>

#include <algorithm>
#include <map>
#include <set>
#include <thread>
#include <tuple>

namespace {

using namespace erhe::geometry;
using namespace region_test;

auto triangulate(const Region_2d& region) -> std::vector<Region_triangle>
{
    std::vector<Region_triangle> triangles;
    EXPECT_EQ(region_triangulate(region, triangles), Region_status::ok);
    return triangles;
}

// Areas, orientation, and each loop edge once, each inner edge once in both directions
void expect_triangulation(const Region_2d& region, const std::vector<Region_triangle>& triangles)
{
    const std::span<const Region_point>                     points = region.get_points();
    std::map<std::pair<Region_point, Region_point>, int>    uses;
    std::set<std::pair<Region_point, Region_point>>         loop_edges;
    Int128                                                  twice_area;
    for (const Region_triangle& triangle : triangles) {
        const Region_point& a = points[triangle[0]];
        const Region_point& b = points[triangle[1]];
        const Region_point& c = points[triangle[2]];
        const Int128 area = Int128::product(b.x - a.x, c.y - a.y) - Int128::product(b.y - a.y, c.x - a.x);
        EXPECT_EQ(area.sign(), 1);
        twice_area += area;
        ++uses[{a, b}];
        ++uses[{b, c}];
        ++uses[{c, a}];
    }
    EXPECT_EQ(twice_area, region_twice_area(region));
    for (const Region_loop& loop : region.get_loops()) {
        for (uint32_t i = 0; i < loop.point_count; ++i) {
            loop_edges.emplace(points[loop.first_point + i], points[loop.first_point + ((i + 1) % loop.point_count)]);
        }
    }
    std::size_t loop_edge_uses = 0;
    for (const auto& [edge, count] : uses) {
        EXPECT_EQ(count, 1);
        const bool is_loop_edge = loop_edges.contains(edge);
        EXPECT_EQ(uses.contains({edge.second, edge.first}), !is_loop_edge);
        loop_edge_uses += is_loop_edge ? 1 : 0;
    }
    EXPECT_EQ(loop_edge_uses, loop_edges.size());
}

// A plate with a grid of round holes, some of them with an island
auto make_perforated_plate(const int count, const double chord_error) -> Region_2d
{
    std::vector<Region_polyline> polylines;
    const double size = static_cast<double>(count);
    polylines.push_back({.points = {{0.0, 0.0}, {size, 0.0}, {size, size}, {0.0, size}}, .edge_names = {}});
    for (int y = 0; y < count; ++y) {
        for (int x = 0; x < count; ++x) {
            const glm::dvec2 center{static_cast<double>(x) + 0.5, static_cast<double>(y) + 0.5};
            EXPECT_EQ(region_ellipse_points(center, glm::dvec2{0.4}, chord_error, polylines.emplace_back().points), Region_status::ok);
            if (((x + y) % 3) == 0) {
                EXPECT_EQ(region_ellipse_points(center, glm::dvec2{0.2}, chord_error, polylines.emplace_back().points), Region_status::ok);
            }
        }
    }
    Region_2d region;
    EXPECT_EQ(region_from_polylines(polylines, Region_fill_rule::even_odd, region), Region_status::ok);
    return region;
}

} // anonymous namespace

TEST(Region_triangulate, simple_shapes)
{
    const Region_2d square    = make_rectangle(0.0, 0.0, 1.0, 1.0);
    const Region_2d ring      = combine(Region_operation::difference, make_rectangle(0.0, 0.0, 3.0, 3.0), make_rectangle(1.0, 1.0, 2.0, 2.0));
    const Region_2d island    = combine(Region_operation::union_, ring, make_rectangle(1.25, 1.25, 1.75, 1.75));
    const Region_2d corners   = combine(Region_operation::union_, square, make_rectangle(1.0, 1.0, 2.0, 2.0));
    const Region_2d touching  = combine(Region_operation::difference, make_rectangle(0.0, 0.0, 4.0, 4.0), make_region({{2.0, 0.0}, {3.0, 1.0}, {2.0, 2.0}, {1.0, 1.0}}));
    const Region_2d two_holes = combine(Region_operation::difference, make_rectangle(-1.0, -1.0, 3.0, 3.0), corners);
    for (const Region_2d* region : {&square, &ring, &island, &corners, &touching, &two_holes}) {
        expect_triangulation(*region, triangulate(*region));
    }
    EXPECT_EQ(triangulate(square).size(), 2u);
    EXPECT_EQ(triangulate(ring).size(), 8u);
    EXPECT_TRUE(triangulate(Region_2d{}).empty());

    // A point on a straight edge, kept for its names, is used too.
    const Region_2d named = make_region({{0.0, 0.0}, {1.0, 0.0}, {2.0, 0.0}, {2.0, 1.0}, {0.0, 1.0}}, {"a", "b", "", "", ""});
    ASSERT_EQ(named.get_points().size(), 5u);
    expect_triangulation(named, triangulate(named));
    EXPECT_EQ(triangulate(named).size(), 3u);

    const double    limit = 4194304.0;
    const Region_2d big   = combine(Region_operation::difference, make_rectangle(-limit, -limit, limit, limit), make_circle({0.3, 0.1}, 0.5, 0.001));
    expect_triangulation(big, triangulate(big));
}

TEST(Region_triangulate, random_regions)
{
    std::mt19937 random{3};
    for (int round = 0; round < 200; ++round) {
        const double size = ((round % 4) == 0) ? 0.0002 : (((round % 4) == 1) ? 4000000.0 : 10.0);
        Region_2d    region;
        if (make_random_region(random, 3 + (round % 50), size, region)) {
            expect_triangulation(region, triangulate(region));
        }
    }
}

// Geogram starts its searches at random: neither its state nor other threads may show in the result.
TEST(Region_triangulate, repeatable)
{
    std::mt19937 random{17};
    const Region_2d regions[3] = {
        make_perforated_plate(6, 0.002), // many points on common circles, where Delaunay has to choose
        make_region(make_random_points(random, 60, 10.0)),
        make_circle({0.0, 0.0}, 1.0, 0.00001)
    };
    uint64_t hash = 14695981039346656037u;
    for (const Region_2d& region : regions) {
        const std::vector<Region_triangle> expected = triangulate(region);
        for (const Region_triangle& triangle : expected) {
            for (const uint32_t index : triangle) {
                hash = (hash ^ index) * 1099511628211u;
            }
        }
        expect_triangulation(region, expected);
        for (int seed = 0; seed < 20; ++seed) {
            {
                const std::lock_guard<std::recursive_mutex> lock{geogram_lock()};
                GEO::Numeric::random_reset(seed);
            }
            EXPECT_EQ(triangulate(region), expected) << seed;
        }
        std::vector<std::vector<Region_triangle>> results(8);
        std::vector<std::thread>                  threads;
        for (std::vector<Region_triangle>& result : results) {
            threads.emplace_back([&result, &region]() {
                for (int i = 0; i < 4; ++i) {
                    result = triangulate(region);
                }
            });
        }
        for (std::thread& thread : threads) {
            thread.join();
        }
        for (const std::vector<Region_triangle>& result : results) {
            EXPECT_EQ(result, expected);
        }
    }
    EXPECT_EQ(hash, 12407790789721963165u); // as first computed; another platform has to give the same
}

TEST(Region_triangulate, thousands_of_edges)
{
    const Region_2d plate = make_perforated_plate(16, 0.001);
    EXPECT_GT(plate.get_points().size(), 5000u);
    expect_triangulation(plate, triangulate(plate));

    Region_2d grown;
    ASSERT_EQ(region_offset(plate, {.delta = 0.03, .join = Region_join::round}, grown), Region_status::ok);
    expect_triangulation(grown, triangulate(grown));
}

namespace {

auto make_pieces(const Region_2d& region) -> Region_pieces
{
    Region_pieces pieces;
    EXPECT_EQ(region_convex_pieces(region, pieces), Region_status::ok);
    return pieces;
}

// Strictly convex, covering the region once, with each edge of an outline once and each inner edge by two pieces.
void expect_pieces(const Region_2d& region, const Region_pieces& result)
{
    const std::span<const Region_point>         points = region.get_points();
    std::map<std::pair<uint32_t, uint32_t>, int> uses;
    Int128                                       twice_area;
    for (const std::vector<uint32_t>& piece : result.pieces) {
        ASSERT_GE(piece.size(), 3u);
        for (std::size_t i = 0; i < piece.size(); ++i) {
            const Region_point& a     = points[piece[i]];
            const Region_point& b     = points[piece[(i + 1) % piece.size()]];
            const Region_point& c     = points[piece[(i + 2) % piece.size()]];
            const Int128        cross = Int128::product(b.x - a.x, c.y - b.y) - Int128::product(b.y - a.y, c.x - b.x);
            EXPECT_EQ(cross.sign(), 1);
            twice_area += Int128::product(a.x, b.y) - Int128::product(a.y, b.x);
            ++uses[{piece[i], piece[(i + 1) % piece.size()]}];
        }
    }
    EXPECT_EQ(twice_area, region_twice_area(region));
    std::size_t        loop_edges = 0;
    std::set<uint32_t> used;
    for (const std::vector<uint32_t>& outline : result.outlines) {
        for (std::size_t i = 0; i < outline.size(); ++i) {
            const std::pair<uint32_t, uint32_t> edge{outline[i], outline[(i + 1) % outline.size()]};
            const Region_loop& loop = *std::ranges::find_if(region.get_loops(), [&edge](const Region_loop& l) { return edge.first < (l.first_point + l.point_count); });
            EXPECT_EQ(points[edge.second], points[loop.first_point + (((edge.first - loop.first_point) + 1) % loop.point_count)]);
            EXPECT_EQ(uses.count(edge), 1u);
            EXPECT_FALSE(uses.contains({edge.second, edge.first}));
            EXPECT_TRUE(used.insert(edge.first).second);
            ++loop_edges;
        }
    }
    EXPECT_EQ(loop_edges, points.size());
    std::size_t outer_edges = 0;
    for (const auto& [edge, count] : uses) {
        EXPECT_EQ(count, 1);
        outer_edges += uses.contains({edge.second, edge.first}) ? 0 : 1;
    }
    EXPECT_EQ(outer_edges, loop_edges);
}

} // anonymous namespace

TEST(Region_convex_pieces, convex_outlines_are_one_piece)
{
    const Region_2d square = make_rectangle(0.0, 0.0, 1.0, 1.0);
    const Region_2d circle = make_circle({0.3, 0.1}, 0.5, 0.0001);
    const Region_2d ring   = combine(Region_operation::difference, make_rectangle(0.0, 0.0, 3.0, 3.0), make_rectangle(1.0, 1.0, 2.0, 2.0));
    const Region_2d corner = make_region({{0.0, 0.0}, {2.0, 0.0}, {2.0, 1.0}, {1.0, 1.0}, {1.0, 2.0}, {0.0, 2.0}});
    for (const Region_2d* const region : {&square, &circle, &ring, &corner}) {
        expect_pieces(*region, make_pieces(*region));
    }
    EXPECT_EQ(make_pieces(square).pieces.size(), 1u);
    EXPECT_EQ(make_pieces(circle).pieces.size(), 1u);
    EXPECT_LE(make_pieces(ring).pieces.size(), 5u);
    EXPECT_EQ(make_pieces(ring).outlines, (std::vector<std::vector<uint32_t>>{{0, 1, 2, 3}, {4, 5, 6, 7}}));
    EXPECT_EQ(make_pieces(corner).pieces.size(), 2u);
    EXPECT_TRUE(make_pieces(Region_2d{}).pieces.empty());

    // A point on a straight edge is no corner of a piece that turns there.
    const Region_2d named = make_region({{0.0, 0.0}, {1.0, 0.0}, {2.0, 0.0}, {2.0, 1.0}, {0.0, 1.0}}, {"a", "b", "", "", ""});
    expect_pieces(named, make_pieces(named));
    EXPECT_EQ(make_pieces(named).pieces.size(), 2u);
}

// A corner that turns enough, but of edges so short that float would lose it, keeps an inner edge.
TEST(Region_convex_pieces, a_flat_corner_keeps_an_inner_edge)
{
    const Region_2d region = make_region({{0.0, 0.0}, {0.02, -0.00001}, {2.0, 0.0}, {2.0, 1.0}, {0.0, 1.0}}); // 10 units
    EXPECT_EQ(make_pieces(region).pieces.size(), 1u);
    Region_pieces pieces;
    ASSERT_EQ(region_convex_pieces(region, pieces, 5.0), Region_status::ok);
    EXPECT_EQ(pieces.pieces.size(), 1u);
    ASSERT_EQ(region_convex_pieces(region, pieces, 16.0), Region_status::ok);
    expect_pieces(region, pieces);
    EXPECT_EQ(pieces.pieces.size(), 2u);
}

// Two bodies that touch stay two outlines; a hole that touches the outer, or another hole, is one outline with it.
TEST(Region_convex_pieces, outlines_keep_to_one_corner_where_loops_touch)
{
    const Region_2d square    = make_rectangle(0.0, 0.0, 1.0, 1.0);
    const Region_2d corners   = combine(Region_operation::union_, square, make_rectangle(1.0, 1.0, 2.0, 2.0));
    const Region_2d touching  = combine(Region_operation::difference, make_rectangle(0.0, 0.0, 4.0, 4.0), make_region({{2.0, 0.0}, {3.0, 1.0}, {2.0, 2.0}, {1.0, 1.0}}));
    const Region_2d two_holes = combine(Region_operation::difference, make_rectangle(-1.0, -1.0, 3.0, 3.0), corners);
    for (const auto& [region, loop_count, outline_count] : {std::tuple{&corners, 2u, 2u}, std::tuple{&touching, 2u, 1u}, std::tuple{&two_holes, 3u, 2u}}) {
        std::vector<uint32_t> first_index;
        EXPECT_EQ(region_shared_points(*region, first_index), 1u);
        EXPECT_EQ(region->get_loops().size(), loop_count);
        const Region_pieces pieces = make_pieces(*region);
        expect_pieces(*region, pieces);
        EXPECT_EQ(pieces.outlines.size(), outline_count);
    }
}

TEST(Region_convex_pieces, random_regions)
{
    std::mt19937 random{5};
    for (int round = 0; round < 200; ++round) {
        const double size = ((round % 4) == 0) ? 0.0002 : (((round % 4) == 1) ? 4000000.0 : 10.0);
        Region_2d    region;
        if (make_random_region(random, 3 + (round % 50), size, region)) {
            expect_pieces(region, make_pieces(region));
        }
    }
}

TEST(Region_convex_pieces, repeatable)
{
    const Region_2d     plate    = make_perforated_plate(6, 0.002);
    const Region_pieces expected = make_pieces(plate);
    expect_pieces(plate, expected);
    EXPECT_LT(expected.pieces.size(), triangulate(plate).size() / 2);
    std::vector<Region_pieces> results(8);
    std::vector<std::thread>   threads;
    for (Region_pieces& result : results) {
        threads.emplace_back([&result, &plate]() { result = make_pieces(plate); });
    }
    for (std::thread& thread : threads) {
        thread.join();
    }
    for (const Region_pieces& result : results) {
        EXPECT_EQ(result, expected);
    }
    uint64_t hash = 14695981039346656037u;
    for (const std::vector<uint32_t>& piece : expected.pieces) {
        hash = (hash ^ piece.size()) * 1099511628211u;
        for (const uint32_t index : piece) {
            hash = (hash ^ index) * 1099511628211u;
        }
    }
    EXPECT_EQ(hash, 2057081814520436585u); // as first computed; another platform has to give the same
}
