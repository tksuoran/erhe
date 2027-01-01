#include "region_test_tools.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <numbers>
#include <set>
#include <thread>
#include <tuple>

namespace region_test {

namespace {

using erhe::geometry::Int128;

auto get_side(const Region_point& a, const Region_point& b, const Region_point& c) -> int
{
    return (Int128::product(b.x - a.x, c.y - a.y) - Int128::product(b.y - a.y, c.x - a.x)).sign();
}

auto is_on_edge(const Region_point& point, const Region_point& a, const Region_point& b) -> bool
{
    return
        (point != a) && (point != b) && (get_side(a, b, point) == 0) &&
        (point.x >= std::min(a.x, b.x)) && (point.x <= std::max(a.x, b.x)) &&
        (point.y >= std::min(a.y, b.y)) && (point.y <= std::max(a.y, b.y));
}

} // anonymous namespace

void expect_valid(const Region_2d& region)
{
    using namespace erhe::geometry;
    const std::span<const Region_point> points = region.get_points();
    std::vector<std::pair<Region_point, Region_point>> edges;
    ASSERT_EQ(points.size(), region.get_edge_names().size());
    std::size_t point_count = 0;
    for (std::size_t loop_index = 0; loop_index < region.get_loops().size(); ++loop_index) {
        const Region_loop& loop = region.get_loops()[loop_index];
        ASSERT_EQ(loop.first_point, point_count);
        ASSERT_GE(loop.point_count, 3u);
        point_count += loop.point_count;
        Int128                 twice_area;
        std::set<Region_point> once;
        for (uint32_t i = 0; i < loop.point_count; ++i) {
            const Region_point& p = points[loop.first_point + i];
            const Region_point& q = points[loop.first_point + ((i + 1) % loop.point_count)];
            twice_area += Int128::product(p.x, q.y) - Int128::product(q.x, p.y);
            edges.emplace_back(p, q);
            EXPECT_TRUE(once.insert(p).second);
            EXPECT_GE(p, points[loop.first_point]);
        }
        EXPECT_EQ(twice_area.sign(), (loop.kind == Region_loop_kind::outer) ? 1 : -1);
        if (loop.kind == Region_loop_kind::hole) {
            ASSERT_NE(loop.parent, region_no_loop);
        }
        if (loop.parent != region_no_loop) {
            EXPECT_NE(region.get_loops()[loop.parent].kind, loop.kind);
        }
    }
    EXPECT_EQ(points.size(), point_count);
    for (std::size_t i = 0; i < edges.size(); ++i) {
        const auto& [a, b] = edges[i];
        for (std::size_t j = i + 1; j < edges.size(); ++j) {
            const auto& [c, d] = edges[j];
            const bool crosses = ((get_side(a, b, c) * get_side(a, b, d)) < 0) && ((get_side(c, d, a) * get_side(c, d, b)) < 0);
            ASSERT_FALSE(crosses);
            ASSERT_FALSE(is_on_edge(a, c, d) || is_on_edge(b, c, d) || is_on_edge(c, a, b) || is_on_edge(d, a, b));
            ASSERT_FALSE(((a == c) && (b == d)) || ((a == d) && (b == c)));
        }
    }
}

} // namespace region_test

namespace {

using namespace erhe::geometry;
using namespace region_test;

auto offset(const Region_2d& region, const double delta, const Region_join join, const double chord_error = 0.001) -> Region_2d
{
    Region_2d result;
    EXPECT_EQ(region_offset(region, {.delta = delta, .join = join, .chord_error = chord_error}, result), Region_status::ok);
    expect_valid(result);
    return result;
}

auto count_loops(const Region_2d& region, const Region_loop_kind kind) -> int
{
    int count = 0;
    for (const Region_loop& loop : region.get_loops()) {
        count += (loop.kind == kind) ? 1 : 0;
    }
    return count;
}

// Length of the edges by name, in meters
auto get_name_lengths(const Region_2d& region) -> std::map<std::string, double>
{
    std::map<std::string, double> lengths;
    for (const Region_loop& loop : region.get_loops()) {
        for (uint32_t i = 0; i < loop.point_count; ++i) {
            const glm::dvec2 p = region_to_meters(region.get_points()[loop.first_point + i]);
            const glm::dvec2 q = region_to_meters(region.get_points()[loop.first_point + ((i + 1) % loop.point_count)]);
            lengths[std::string{region.get_edge_name(loop.first_point + i)}] += glm::length(q - p);
        }
    }
    return lengths;
}

// The name of the edge with this middle
auto get_name_at(const Region_2d& region, const glm::dvec2& middle) -> std::string
{
    for (const Region_loop& loop : region.get_loops()) {
        for (uint32_t i = 0; i < loop.point_count; ++i) {
            const glm::dvec2 p = region_to_meters(region.get_points()[loop.first_point + i]);
            const glm::dvec2 q = region_to_meters(region.get_points()[loop.first_point + ((i + 1) % loop.point_count)]);
            if (glm::length((0.5 * (p + q)) - middle) < 1e-5) {
                return std::string{region.get_edge_name(loop.first_point + i)};
            }
        }
    }
    return "(no such edge)";
}

} // anonymous namespace

TEST(Int128, arithmetic)
{
    constexpr int64_t big = (int64_t{1} << 62) + 12345;
    EXPECT_EQ(Int128::product(3, -4), Int128{-12});
    EXPECT_EQ(Int128::product(-3, -4), Int128{12});
    EXPECT_EQ(Int128::product(big, big) - Int128::product(big, big - 1), Int128{big});
    EXPECT_EQ((Int128::product(big, -big) + Int128::product(big, big)).sign(), 0);
    EXPECT_LT(Int128::product(big, -big), Int128{0});
    EXPECT_LT(Int128::product(big, big - 1), Int128::product(big, big));
    EXPECT_DOUBLE_EQ(Int128::product(big, -big).to_double(), -static_cast<double>(big) * static_cast<double>(big));
    EXPECT_EQ(Int128::product(std::numeric_limits<int64_t>::min(), 1), Int128{std::numeric_limits<int64_t>::min()});
}

TEST(Region_2d, polyline_gives_canonical_loop)
{
    const Region_2d region = make_rectangle(-1.0, -2.0, 1.0, 2.0);
    expect_valid(region);
    ASSERT_EQ(region.get_loops().size(), 1u);
    EXPECT_EQ(region.get_points().size(), 4u);
    EXPECT_EQ(region_area(region), 8.0);
    EXPECT_EQ(region.get_points()[0], (Region_point{-1048576, -2097152}));
    EXPECT_EQ(region.get_points()[1], (Region_point{1048576, -2097152}));

    glm::dvec2 min;
    glm::dvec2 max;
    ASSERT_TRUE(region_bounds(region, min, max));
    EXPECT_EQ(min, glm::dvec2(-1.0, -2.0));
    EXPECT_EQ(max, glm::dvec2(1.0, 2.0));
    EXPECT_FALSE(region_bounds(Region_2d{}, min, max));

    // Another start, the other direction, repeated and collinear points give the same region.
    EXPECT_EQ(region, make_region({{1.0, 2.0}, {-1.0, 2.0}, {-1.0, -2.0}, {1.0, -2.0}}));
    EXPECT_EQ(region, make_region({{-1.0, 2.0}, {1.0, 2.0}, {1.0, 2.0}, {1.0, 0.5}, {1.0, -2.0}, {-1.0, -2.0}, {-1.0, 2.0}}));
}

TEST(Region_2d, polyline_refusals)
{
    Region_2d region = make_rectangle(0.0, 0.0, 1.0, 1.0);
    const Region_2d before = region;
    const double    nan    = std::numeric_limits<double>::quiet_NaN();
    const double    inf    = std::numeric_limits<double>::infinity();
    const auto      refuse = [&region](const std::vector<glm::dvec2>& points) { return region_from_polyline({.points = points, .edge_names = {}}, region); };
    EXPECT_EQ(refuse({}),                                             Region_status::no_area);
    EXPECT_EQ(refuse({{1.0, 1.0}}),                                   Region_status::no_area);
    EXPECT_EQ(refuse({{0.0, 0.0}, {1.0, 1.0}}),                       Region_status::no_area);
    EXPECT_EQ(refuse({{0.0, 0.0}, {1.0, 1.0}, {3.0, 3.0}}),           Region_status::no_area);
    EXPECT_EQ(refuse({{0.0, 0.0}, {1e-9, 0.0}, {0.0, 1e-9}}),         Region_status::no_area);
    EXPECT_EQ(refuse({{0.0, 0.0}, {nan, 0.0}, {0.0, 1.0}}),           Region_status::not_finite);
    EXPECT_EQ(refuse({{0.0, 0.0}, {inf, 0.0}, {0.0, 1.0}}),           Region_status::not_finite);
    EXPECT_EQ(refuse({{0.0, 0.0}, {4194305.0, 0.0}, {0.0, 1.0}}),     Region_status::out_of_range);
    EXPECT_EQ(refuse({{0.0, 0.0}, {1e300, 0.0}, {0.0, 1.0}}),         Region_status::out_of_range);
    EXPECT_EQ(region_from_polyline({.points = {{0.0, 0.0}, {1.0, 0.0}, {0.0, 1.0}}, .edge_names = {"a"}}, region), Region_status::bad_parameter);
    EXPECT_EQ(region, before);
    EXPECT_STREQ(c_str(Region_status::no_area), "the outline encloses no area");

    EXPECT_EQ(refuse({{-4194304.0, -4194304.0}, {4194304.0, -4194304.0}, {4194304.0, 4194304.0}, {-4194304.0, 4194304.0}}), Region_status::ok);
    EXPECT_EQ(region_area(region), 8388608.0 * 8388608.0);
    EXPECT_EQ(region_offset(region, {.delta = 1.0}, region), Region_status::out_of_range);
}

TEST(Region_2d, polyline_that_crosses_itself)
{
    const std::vector<glm::dvec2> bow_tie{{0.0, 0.0}, {2.0, 2.0}, {2.0, 0.0}, {0.0, 2.0}};
    const Region_2d               region = make_region(bow_tie);
    expect_valid(region);
    EXPECT_EQ(region.get_loops().size(), 2u); // triangles that touch at (1, 1)
    EXPECT_EQ(region_area(region), 2.0);

    // A square walked twice, and one inside another
    EXPECT_EQ(make_region({{0.0, 0.0}, {1.0, 0.0}, {1.0, 1.0}, {0.0, 1.0}, {0.0, 0.0}, {1.0, 0.0}, {1.0, 1.0}, {0.0, 1.0}}), make_rectangle(0.0, 0.0, 1.0, 1.0));
    const Region_polyline squares[2] = {
        {.points = {{0.0, 0.0}, {3.0, 0.0}, {3.0, 3.0}, {0.0, 3.0}}, .edge_names = {}},
        {.points = {{1.0, 1.0}, {2.0, 1.0}, {2.0, 2.0}, {1.0, 2.0}}, .edge_names = {}}
    };
    Region_2d nonzero;
    Region_2d even_odd;
    EXPECT_EQ(region_from_polylines(squares, Region_fill_rule::nonzero,  nonzero),  Region_status::ok);
    EXPECT_EQ(region_from_polylines(squares, Region_fill_rule::even_odd, even_odd), Region_status::ok);
    EXPECT_EQ(region_area(nonzero),  9.0);
    EXPECT_EQ(region_area(even_odd), 8.0);
    expect_valid(even_odd);
}

TEST(Region_2d, polylines_round_trip)
{
    const Region_2d plate = make_rectangle(-3.0, -2.0, 3.0, 2.0, {"bottom", "", "top", ""});
    const Region_2d ring  = combine(Region_operation::difference, plate, make_circle({0.3, 0.1}, 1.2, 0.001, "bore"));
    std::vector<Region_polyline> polylines;
    region_to_polylines(ring, polylines);
    ASSERT_EQ(polylines.size(), 2u);
    Region_2d back;
    ASSERT_EQ(region_from_polylines(polylines, Region_fill_rule::nonzero, back), Region_status::ok); // the hole is clockwise
    EXPECT_EQ(back, ring);

    region_to_polylines(Region_2d{}, polylines);
    EXPECT_TRUE(polylines.empty());
    EXPECT_EQ(region_from_polylines(polylines, Region_fill_rule::nonzero, back), Region_status::ok);
    EXPECT_TRUE(back.is_empty());
}

TEST(Region_2d, boolean_of_squares)
{
    const Region_2d a = make_rectangle(0.0, 0.0, 2.0, 2.0);
    const Region_2d b = make_rectangle(1.0, 1.0, 3.0, 3.0);
    const Region_2d union_region        = combine(Region_operation::union_,       a, b);
    const Region_2d difference_region   = combine(Region_operation::difference,   a, b);
    const Region_2d intersection_region = combine(Region_operation::intersection, a, b);
    const Region_2d xor_region          = combine(Region_operation::xor_,         a, b);
    for (const Region_2d* region : {&union_region, &difference_region, &intersection_region, &xor_region}) {
        expect_valid(*region);
    }
    EXPECT_EQ(region_area(union_region), 7.0);
    EXPECT_EQ(region_area(difference_region), 3.0);
    EXPECT_EQ(intersection_region, make_rectangle(1.0, 1.0, 2.0, 2.0));
    EXPECT_EQ(region_area(xor_region), 6.0);
    EXPECT_EQ(count_loops(xor_region, Region_loop_kind::outer), 2); // they touch at two corners
    EXPECT_EQ(union_region, combine(Region_operation::union_, b, a));
}

TEST(Region_2d, boolean_with_empty_and_equal)
{
    const Region_2d a = make_circle({0.1, 0.2}, 1.0, 0.001);
    const Region_2d empty;
    EXPECT_EQ(combine(Region_operation::union_, a, empty), a);
    EXPECT_EQ(combine(Region_operation::union_, empty, a), a);
    EXPECT_EQ(combine(Region_operation::difference, a, empty), a);
    EXPECT_EQ(combine(Region_operation::union_, a, a), a);
    EXPECT_EQ(combine(Region_operation::intersection, a, a), a);
    EXPECT_TRUE(combine(Region_operation::difference, a, a).is_empty());
    EXPECT_TRUE(combine(Region_operation::xor_, a, a).is_empty());
    EXPECT_TRUE(combine(Region_operation::intersection, a, empty).is_empty());
    EXPECT_TRUE(combine(Region_operation::intersection, a, make_rectangle(5.0, 5.0, 6.0, 6.0)).is_empty());
    EXPECT_EQ(region_area(empty), 0.0);
}

// Crossings of these edges lie on the grid, so no area is rounded away.
TEST(Region_2d, area_identity_is_exact)
{
    std::mt19937 random{7};
    for (int round = 0; round < 60; ++round) {
        const double cell = ((round % 2) == 0) ? 0.25 : (4.0 * unit); // 4 units: nothing is close enough to snap
        Region_2d regions[2];
        for (Region_2d& region : regions) {
            for (int i = 0; i < 12; ++i) {
                const double x = static_cast<double>(random() % 64) * cell;
                const double y = static_cast<double>(random() % 64) * cell;
                const double w = static_cast<double>(1 + (random() % 16)) * cell;
                const double h = static_cast<double>(1 + (random() % 16)) * cell;
                const Region_2d shape = ((random() % 2) == 0)
                    ? make_rectangle(x, y, x + w, y + h)
                    : make_region({{x, y - w}, {x + w, y}, {x, y + w}, {x - w, y}});
                region = combine(((random() % 4) == 0) ? Region_operation::difference : Region_operation::union_, region, shape);
            }
            expect_valid(region);
        }
        const Region_2d union_region        = combine(Region_operation::union_,       regions[0], regions[1]);
        const Region_2d intersection_region = combine(Region_operation::intersection, regions[0], regions[1]);
        const Region_2d difference_region   = combine(Region_operation::difference,   regions[0], regions[1]);
        const Region_2d xor_region          = combine(Region_operation::xor_,         regions[0], regions[1]);
        expect_valid(union_region);
        expect_valid(intersection_region);
        expect_valid(difference_region);
        expect_valid(xor_region);
        EXPECT_EQ(region_twice_area(regions[0]) + region_twice_area(regions[1]), region_twice_area(union_region) + region_twice_area(intersection_region));
        EXPECT_EQ(region_twice_area(difference_region) + region_twice_area(intersection_region), region_twice_area(regions[0]));
        EXPECT_EQ(region_twice_area(xor_region) + region_twice_area(intersection_region), region_twice_area(union_region));
    }
}

TEST(Region_2d, random_curves_stay_valid)
{
    std::mt19937 random{11};
    int          refused_count = 0;
    for (int round = 0; round < 200; ++round) {
        const double    size = ((round % 4) == 0) ? 0.0002 : (((round % 4) == 1) ? 4000000.0 : 10.0);
        const int       count = 3 + (round % 40);
        Region_2d regions[2];
        const bool has_a = make_random_region(random, count, size, regions[0]);
        const bool has_b = make_random_region(random, count, size, regions[1]);
        if (!has_a || !has_b) {
            ++refused_count;
            continue;
        }
        expect_valid(regions[0]);
        expect_valid(regions[1]);
        bool   is_refused = false;
        double areas[4]   = {};
        for (const Region_operation operation : {Region_operation::union_, Region_operation::difference, Region_operation::intersection, Region_operation::xor_}) {
            Region_2d           result = regions[0];
            const Region_status status = region_boolean(operation, regions[0], regions[1], result);
            if ((size < 0.01) && (status == Region_status::self_intersection)) {
                EXPECT_EQ(result, regions[0]); // untouched
                is_refused = true;
                break;
            }
            ASSERT_EQ(status, Region_status::ok) << round;
            expect_valid(result);
            areas[static_cast<int>(operation)] = region_area(result);
            EXPECT_FALSE(get_name_lengths(result).contains("")) << round; // each edge found its source
        }
        if (is_refused) {
            ++refused_count;
            continue;
        }
        // A crossing moves by about a unit, so the area by about the length of the edges.
        const double tolerance = 40.0 * static_cast<double>(count * count) * size * unit;
        EXPECT_NEAR(region_area(regions[0]) + region_area(regions[1]), areas[0] + areas[2], tolerance) << round;
        EXPECT_NEAR(region_area(regions[0]), areas[1] + areas[2], tolerance) << round;
        EXPECT_NEAR(areas[0], areas[3] + areas[2], tolerance) << round;
    }
    EXPECT_LT(refused_count, 30); // of the 50 rounds with a size of 200 units
}

TEST(Region_2d, holes_and_islands)
{
    Region_2d region = make_rectangle(0.0, 0.0, 10.0, 10.0);
    region = combine(Region_operation::difference, region, make_rectangle(1.0, 1.0, 9.0, 9.0));
    region = combine(Region_operation::union_,     region, make_rectangle(2.0, 2.0, 8.0, 8.0));
    region = combine(Region_operation::difference, region, make_rectangle(3.0, 3.0, 4.0, 4.0));
    region = combine(Region_operation::difference, region, make_rectangle(5.0, 5.0, 6.0, 6.0));
    expect_valid(region);
    ASSERT_EQ(region.get_loops().size(), 5u);
    EXPECT_EQ(region_area(region), ((100.0 - 64.0) + 36.0) - 2.0);
    const std::span<const Region_loop> loops = region.get_loops();
    EXPECT_EQ(loops[0].kind, Region_loop_kind::outer);
    EXPECT_EQ(loops[0].parent, region_no_loop);
    EXPECT_EQ(loops[1].kind, Region_loop_kind::hole);
    EXPECT_EQ(loops[1].parent, 0);
    EXPECT_EQ(loops[2].kind, Region_loop_kind::outer);
    EXPECT_EQ(loops[2].parent, 1);
    EXPECT_EQ(loops[3].parent, 2);
    EXPECT_EQ(loops[4].parent, 2);
}

TEST(Region_2d, touching_loops_and_shared_edges)
{
    // Corner to corner: two loops with a point in common
    const Region_2d corners = combine(Region_operation::union_, make_rectangle(0.0, 0.0, 1.0, 1.0), make_rectangle(1.0, 1.0, 2.0, 2.0));
    expect_valid(corners);
    EXPECT_EQ(count_loops(corners, Region_loop_kind::outer), 2);

    // A corner on an edge: that edge gets the point
    const Region_2d tip = combine(Region_operation::union_, make_rectangle(0.0, 0.0, 2.0, 1.0), make_region({{1.0, 1.0}, {2.0, 2.0}, {0.0, 2.0}}));
    expect_valid(tip);
    EXPECT_EQ(tip.get_points().size(), 8u);
    EXPECT_EQ(region_area(tip), 3.0);

    // A hole that touches the outer
    const Region_2d hole = combine(Region_operation::difference, make_rectangle(0.0, 0.0, 4.0, 4.0), make_region({{2.0, 0.0}, {3.0, 1.0}, {2.0, 2.0}, {1.0, 1.0}}));
    expect_valid(hole);
    EXPECT_EQ(count_loops(hole, Region_loop_kind::outer), 1);
    EXPECT_EQ(count_loops(hole, Region_loop_kind::hole), 1);
    EXPECT_EQ(region_area(hole), 14.0);

    // Two holes that touch each other
    const Region_2d holes = combine(Region_operation::difference, make_rectangle(-1.0, -1.0, 3.0, 3.0), corners);
    expect_valid(holes);
    EXPECT_EQ(count_loops(holes, Region_loop_kind::hole), 2);

    // A shared edge disappears, whole or in part
    EXPECT_EQ(combine(Region_operation::union_, make_rectangle(0.0, 0.0, 1.0, 1.0), make_rectangle(1.0, 0.0, 2.0, 1.0)), make_rectangle(0.0, 0.0, 2.0, 1.0));
    const Region_2d step = combine(Region_operation::union_, make_rectangle(0.0, 0.0, 1.0, 2.0), make_rectangle(1.0, 0.5, 2.0, 1.0));
    expect_valid(step);
    EXPECT_EQ(step.get_points().size(), 8u);
    EXPECT_EQ(combine(Region_operation::difference, step, make_rectangle(1.0, 0.5, 2.0, 1.0)), make_rectangle(0.0, 0.0, 1.0, 2.0));
    EXPECT_TRUE(combine(Region_operation::intersection, make_rectangle(0.0, 0.0, 1.0, 1.0), make_rectangle(1.0, 0.0, 2.0, 1.0)).is_empty());
}

TEST(Region_2d, offset_of_square)
{
    constexpr double side  = 2.0;
    constexpr double delta = 0.25;
    constexpr double chord = 0.001;
    const Region_2d  square = make_rectangle(0.0, 0.0, side, side);
    EXPECT_EQ(offset(square, delta, Region_join::miter), make_rectangle(-delta, -delta, side + delta, side + delta));
    EXPECT_EQ(region_area(offset(square, delta, Region_join::bevel)), (side * side) + (4.0 * side * delta) + (2.0 * delta * delta));

    const double round_area = (side * side) + (4.0 * side * delta) + (std::numbers::pi * delta * delta);
    const double area       = region_area(offset(square, delta, Region_join::round, chord));
    EXPECT_LT(area, round_area);
    EXPECT_GT(area, round_area - (2.0 * std::numbers::pi * delta * chord));

    for (const Region_join join : {Region_join::miter, Region_join::round, Region_join::bevel}) {
        EXPECT_EQ(offset(square, -delta, join), make_rectangle(delta, delta, side - delta, side - delta));
        EXPECT_TRUE(offset(square, -1.0, join).is_empty());
        EXPECT_TRUE(offset(square, -1.5, join).is_empty());
        EXPECT_TRUE(offset(square, -100.0, join).is_empty());
        EXPECT_EQ(offset(square, 0.0, join), square);
        EXPECT_TRUE(offset(Region_2d{}, 1.0, join).is_empty());
    }
}

TEST(Region_2d, offset_stays_within_the_chord_error)
{
    const Region_2d shape = make_region({{0.0, 0.0}, {3.0, 0.2}, {0.8, 0.7}, {2.0, 3.0}}); // sharp and blunt corners, one reflex
    for (const double chord_error : {0.02, 0.001, 0.00002}) {
        for (const double delta : {0.5, -0.05}) {
            const Region_2d grown = offset(shape, delta, Region_join::round, chord_error);
            for (const Region_loop& loop : grown.get_loops()) {
                for (uint32_t i = 0; i < loop.point_count; ++i) {
                    const glm::dvec2 p = region_to_meters(grown.get_points()[loop.first_point + i]);
                    const glm::dvec2 q = region_to_meters(grown.get_points()[loop.first_point + ((i + 1) % loop.point_count)]);
                    for (const glm::dvec2& point : {p, 0.5 * (p + q)}) {
                        double least = 1e9;
                        for (std::size_t k = 0; k < shape.get_points().size(); ++k) {
                            const glm::dvec2 a = region_to_meters(shape.get_points()[k]);
                            const glm::dvec2 b = region_to_meters(shape.get_points()[(k + 1) % shape.get_points().size()]);
                            const double     t = std::clamp(glm::dot(point - a, b - a) / glm::dot(b - a, b - a), 0.0, 1.0);
                            least = std::min(least, glm::length(point - (a + (t * (b - a)))));
                        }
                        EXPECT_NEAR(least, std::abs(delta), chord_error + (2.0 * unit));
                    }
                }
            }
        }
    }
}

TEST(Region_2d, offset_of_holes_and_gaps)
{
    const Region_2d ring = combine(Region_operation::difference, make_rectangle(0.0, 0.0, 4.0, 4.0), make_rectangle(1.0, 1.0, 3.0, 3.0));
    const Region_2d grown = offset(ring, 0.5, Region_join::miter);
    EXPECT_EQ(region_area(grown), 25.0 - 1.0);
    EXPECT_EQ(offset(ring, 1.0, Region_join::miter), make_rectangle(-1.0, -1.0, 5.0, 5.0)); // the hole is closed
    EXPECT_EQ(offset(ring, 2.5, Region_join::miter), make_rectangle(-2.5, -2.5, 6.5, 6.5));
    EXPECT_EQ(region_area(offset(ring, -0.25, Region_join::miter)), (3.5 * 3.5) - (2.5 * 2.5));
    EXPECT_TRUE(offset(ring, -0.5, Region_join::miter).is_empty());

    // A neck is cut, a gap is bridged
    const Region_2d dumbbell = combine(
        Region_operation::union_,
        combine(Region_operation::union_, make_rectangle(0.0, 0.0, 2.0, 2.0), make_rectangle(4.0, 0.0, 6.0, 2.0)),
        make_rectangle(2.0, 0.9, 4.0, 1.1)
    );
    EXPECT_EQ(count_loops(offset(dumbbell, -0.25, Region_join::miter), Region_loop_kind::outer), 2);
    const Region_2d pair = combine(Region_operation::union_, make_rectangle(0.0, 0.0, 2.0, 2.0), make_rectangle(2.5, 0.0, 4.5, 2.0));
    EXPECT_EQ(offset(pair, 0.5, Region_join::miter), make_rectangle(-0.5, -0.5, 5.0, 2.5));
}

TEST(Region_2d, offset_miter_limit_and_smooth_curves)
{
    const Region_2d spike = make_region({{0.0, 0.0}, {10.0, 0.0}, {0.0, 1.0}});
    Region_2d       result;
    ASSERT_EQ(region_offset(spike, {.delta = 0.1, .miter_limit = 4.0}, result), Region_status::ok);
    EXPECT_EQ(result.get_points().size(), 4u); // the sharp corner is cut
    ASSERT_EQ(region_offset(spike, {.delta = 0.1, .miter_limit = 100.0}, result), Region_status::ok);
    EXPECT_EQ(result.get_points().size(), 3u);

    const Region_2d circle = make_circle({0.0, 0.0}, 1.0, 0.001, "rim");
    for (const Region_join join : {Region_join::miter, Region_join::round, Region_join::bevel}) {
        const Region_2d grown = offset(circle, 0.25, join, 0.001);
        if (join == Region_join::miter) {
            EXPECT_EQ(grown.get_points().size(), circle.get_points().size());
        }
        EXPECT_FALSE(get_name_lengths(grown).contains(""));
    }

    EXPECT_EQ(region_offset(spike, {.delta = 0.1, .chord_error = 0.0},  result), Region_status::bad_parameter);
    EXPECT_EQ(region_offset(spike, {.delta = 0.1, .chord_error = -1.0}, result), Region_status::bad_parameter);
    EXPECT_EQ(region_offset(spike, {.delta = 0.1, .miter_limit = 0.5},  result), Region_status::bad_parameter);
    EXPECT_EQ(region_offset(spike, {.delta = std::numeric_limits<double>::quiet_NaN()}, result), Region_status::not_finite);
    EXPECT_EQ(region_offset(spike, {.delta = 1e6, .join = Region_join::round, .chord_error = unit}, result), Region_status::too_many_points);
}

TEST(Region_2d, random_offsets_stay_valid)
{
    std::mt19937 random{23};
    for (int round = 0; round < 250; ++round) {
        const double size = ((round % 5) == 0) ? 0.0005 : 10.0;
        Region_2d    region;
        if (!make_random_region(random, 3 + (round % 20), size, region)) {
            continue;
        }
        for (const Region_join join : {Region_join::miter, Region_join::round, Region_join::bevel}) {
            const double delta = size * ((static_cast<double>(random()) / 4294967296.0) - 0.5) * 0.2;
            Region_2d    result;
            const Region_status status = region_offset(region, {.delta = delta, .join = join, .chord_error = std::max(unit, size * 0.0001)}, result);
            if ((size < 0.01) && (status == Region_status::self_intersection)) {
                continue;
            }
            ASSERT_EQ(status, Region_status::ok) << round;
            expect_valid(result);
            if (std::abs(delta) < (0.5 * unit)) {
                continue; // no edge moves
            }
            if (delta > 0.0) {
                EXPECT_GT(region_area(result), region_area(region));
            } else {
                EXPECT_LT(region_area(result), region_area(region));
            }
        }
    }
}

TEST(Region_2d, fillet_and_chamfer_of_square)
{
    const Region_2d      square = make_rectangle(0.0, 0.0, 2.0, 2.0);
    Region_2d            result;
    Region_corner_report report;
    ASSERT_EQ(region_chamfer(square, {.size = 0.5}, result, report), Region_status::ok);
    expect_valid(result);
    EXPECT_EQ(report.changed_count, 4);
    EXPECT_EQ(report.kept_count, 0);
    EXPECT_EQ(region_area(result), 4.0 - (4.0 * 0.125));

    for (const double radius : {0.5, 1.0}) { // with 1 the edges are used up: a circle
        ASSERT_EQ(region_fillet(square, {.size = radius, .chord_error = 0.001}, result, report), Region_status::ok);
        expect_valid(result);
        EXPECT_EQ(report.changed_count, 4);
        const double expected = 4.0 - ((4.0 - std::numbers::pi) * radius * radius);
        EXPECT_LT(region_area(result), expected);
        EXPECT_GT(region_area(result), expected - (2.0 * std::numbers::pi * radius * 0.001));
    }
    EXPECT_EQ(result, make_circle({1.0, 1.0}, 1.0, 0.001));

    // The edges cannot hold it: the corners stay, and the report says so.
    ASSERT_EQ(region_fillet(square, {.size = 1.01}, result, report), Region_status::ok);
    EXPECT_EQ(result, square);
    EXPECT_EQ(report.changed_count, 0);
    EXPECT_EQ(report.kept_count, 4);
    ASSERT_EQ(region_chamfer(square, {.size = 1.01}, result, report), Region_status::ok);
    EXPECT_EQ(result, square);
    EXPECT_EQ(report.kept_count, 4);

    ASSERT_EQ(region_fillet(square, {.size = 0.0}, result, report), Region_status::ok);
    EXPECT_EQ(result, square);
    EXPECT_EQ(region_fillet (square, {.size = -1.0}, result, report), Region_status::bad_parameter);
    EXPECT_EQ(region_fillet (square, {.size = 0.1, .chord_error = 0.0}, result, report), Region_status::bad_parameter);
    EXPECT_EQ(region_chamfer(square, {.size = 0.1, .min_turn_degrees = 0.0}, result, report), Region_status::bad_parameter);
    EXPECT_EQ(region_chamfer(square, {.size = std::numeric_limits<double>::infinity()}, result, report), Region_status::not_finite);
}

TEST(Region_2d, fillet_of_some_corners)
{
    // An L with one concave corner and a notch whose two corners are too close for the radius
    const Region_2d shape = make_region({{0.0, 0.0}, {4.0, 0.0}, {4.0, 1.0}, {1.0, 1.0}, {1.0, 4.0}, {0.9, 4.0}, {0.0, 4.0}});
    ASSERT_EQ(shape.get_points().size(), 6u);
    Region_2d            result;
    Region_corner_report report;
    const double         cut = 0.2 * 0.2 * (1.0 - (std::numbers::pi / 4.0));
    ASSERT_EQ(region_fillet(shape, {.size = 0.2, .corners = Region_corners::convex}, result, report), Region_status::ok);
    expect_valid(result);
    EXPECT_EQ(report.changed_count, 5);
    EXPECT_NEAR(region_area(result), 7.0 - (5.0 * cut), 0.002);
    ASSERT_EQ(region_fillet(shape, {.size = 0.2, .corners = Region_corners::concave}, result, report), Region_status::ok);
    expect_valid(result);
    EXPECT_EQ(report.changed_count, 1);
    EXPECT_NEAR(region_area(result), 7.0 + cut, 0.0005);
    ASSERT_EQ(region_fillet(shape, {.size = 0.6}, result, report), Region_status::ok); // the ends are 1 wide
    expect_valid(result);
    EXPECT_EQ(report.changed_count, 2); // the corner at the origin and the concave one
    EXPECT_EQ(report.kept_count, 4);

    // The corner of a plate is rounded, its round hole is no corner.
    const Region_2d plate = combine(Region_operation::difference, make_rectangle(0.0, 0.0, 4.0, 4.0), make_circle({2.0, 2.0}, 1.0, 0.005));
    ASSERT_EQ(region_chamfer(plate, {.size = 0.01}, result, report), Region_status::ok);
    EXPECT_EQ(report.changed_count, 4);

    // An arc that reaches into a hole opens it.
    const Region_2d close = combine(Region_operation::difference, make_rectangle(0.0, 0.0, 4.0, 4.0), make_rectangle(0.1, 0.1, 0.5, 0.5));
    ASSERT_EQ(region_fillet(close, {.size = 1.5, .min_turn_degrees = 45.0}, result, report), Region_status::ok);
    expect_valid(result);
    EXPECT_EQ(report.changed_count, 4);
    EXPECT_EQ(count_loops(result, Region_loop_kind::hole), 0);
}

TEST(Region_2d, random_corners_stay_valid)
{
    std::mt19937 random{31};
    for (int round = 0; round < 250; ++round) {
        const Region_2d      region = make_region(make_random_points(random, 3 + (round % 20), 10.0));
        const double         size   = static_cast<double>(random()) / 4294967296.0;
        Region_2d            result;
        Region_corner_report report;
        ASSERT_EQ(region_fillet(region, {.size = size}, result, report), Region_status::ok) << round;
        expect_valid(result);
        ASSERT_EQ(region_chamfer(region, {.size = size}, result, report), Region_status::ok) << round;
        expect_valid(result);
    }
}

TEST(Region_2d, simplify)
{
    const Region_2d circle = make_circle({0.0, 0.0}, 1.0, 0.00001);
    Region_2d       result;
    ASSERT_EQ(region_simplify(circle, 0.001, result), Region_status::ok);
    expect_valid(result);
    EXPECT_LT(result.get_points().size(), circle.get_points().size() / 4);
    EXPECT_NEAR(region_area(result), region_area(circle), 2.0 * std::numbers::pi * 0.001);
    ASSERT_EQ(region_simplify(circle, 0.0, result), Region_status::ok);
    EXPECT_EQ(result, circle);

    // The ends of a name stay, and so does a point where loops touch.
    const Region_2d named = make_region({{0.0, 0.0}, {1.0, -0.001}, {2.0, 0.0}, {2.0, 2.0}, {0.0, 2.0}}, {"a", "b", "", "", ""});
    ASSERT_EQ(region_simplify(named, 0.01, result), Region_status::ok);
    EXPECT_EQ(result, named);
    const Region_2d tip = combine(Region_operation::union_, make_rectangle(0.0, 0.0, 2.0, 1.0), make_region({{1.0, 1.0}, {2.0, 2.0}, {0.0, 2.0}}));
    ASSERT_EQ(region_simplify(tip, 0.01, result), Region_status::ok);
    EXPECT_EQ(result, tip);

    EXPECT_EQ(region_simplify(circle, -1.0, result), Region_status::bad_parameter);
    EXPECT_EQ(region_simplify(circle, std::numeric_limits<double>::quiet_NaN(), result), Region_status::not_finite);
}

TEST(Region_2d, transform)
{
    const Region_2d shape = combine(
        Region_operation::difference,
        make_rectangle(0.0, 0.0, 4.0, 2.0, {"bottom", "right", "top", "left"}),
        make_named_rectangle(1.0, 0.5, 2.0, 1.0, "hole")
    );
    Region_2d result;
    ASSERT_EQ(region_transform(shape, {}, result), Region_status::ok);
    EXPECT_EQ(result, shape);

    ASSERT_EQ(region_transform(shape, {.x_axis = {2.0, 0.0}, .y_axis = {0.0, 3.0}, .translation = {10.0, 0.0}}, result), Region_status::ok);
    expect_valid(result);
    EXPECT_EQ(region_area(result), 6.0 * region_area(shape));
    EXPECT_EQ(get_name_at(result, {18.0, 3.0}), "right");

    // Mirrored in x: what was right is left, and back again it is the same region.
    const Region_transform mirror{.x_axis = {-1.0, 0.0}};
    ASSERT_EQ(region_transform(shape, mirror, result), Region_status::ok);
    expect_valid(result);
    EXPECT_EQ(region_area(result), region_area(shape));
    EXPECT_EQ(get_name_at(result, {-4.0, 1.0}), "right");
    EXPECT_EQ(get_name_at(result, {0.0, 1.0}), "left");
    EXPECT_EQ(get_name_at(result, {-2.0, 0.0}), "bottom");
    EXPECT_EQ(get_name_at(result, {-2.0, 0.75}), "hole");
    ASSERT_EQ(region_transform(result, mirror, result), Region_status::ok); // in place
    EXPECT_EQ(region_area(result), region_area(shape));
    EXPECT_EQ(get_name_at(result, {4.0, 1.0}), "right");

    const glm::dvec2 direction = region_direction(30.0 / 360.0);
    ASSERT_EQ(region_transform(shape, {.x_axis = direction, .y_axis = {-direction.y, direction.x}}, result), Region_status::ok);
    expect_valid(result);
    EXPECT_NEAR(region_area(result), region_area(shape), 1e-4);
    EXPECT_EQ(get_name_lengths(result).size(), 5u);

    const double nan = std::numeric_limits<double>::quiet_NaN();
    EXPECT_EQ(region_transform(shape, {.x_axis = {0.0, 0.0}}, result), Region_status::bad_parameter);
    EXPECT_EQ(region_transform(shape, {.translation = {nan, 0.0}}, result), Region_status::not_finite);
    EXPECT_EQ(region_transform(shape, {.translation = {1e8, 0.0}}, result), Region_status::out_of_range);
    EXPECT_EQ(region_transform(shape, {.x_axis = {1e-9, 0.0}, .y_axis = {0.0, 1e-9}}, result), Region_status::no_area);
}

// An L of two rectangles that share a part of an edge has six corners; where two names meet on a straight line there is one more point.
TEST(Region_2d, union_keeps_a_straight_point_between_two_names_alone)
{
    const auto make_angle = [](const std::string& foot, const std::string& leg) -> Region_2d {
        const auto make_part = [](const double width, const double height, const std::string& name) -> Region_2d {
            return name.empty() ? make_rectangle(0.0, 0.0, width, height) : make_named_rectangle(0.0, 0.0, width, height, name);
        };
        return combine(Region_operation::union_, make_part(0.25, 0.02, foot), make_part(0.02, 0.25, leg));
    };
    EXPECT_EQ(make_angle({}, {}).get_points().size(), 6u);
    EXPECT_EQ(make_angle("angle", "angle").get_points().size(), 6u);
    const Region_2d named = make_angle("foot", "leg");
    EXPECT_EQ(named.get_points().size(), 7u);
    EXPECT_EQ(get_name_at(named, {0.0, 0.01}), "foot"); // of both: the first operand's
    EXPECT_EQ(get_name_at(named, {0.0, 0.135}), "leg");
}

TEST(Region_2d, names_through_booleans)
{
    const Region_2d a = make_rectangle(0.0, 0.0, 4.0, 2.0, {"a.bottom", "a.right", "a.top", "a.left"});

    // Subtracted: the edges of b are walked backwards, those of a are cut in two.
    const Region_2d slot   = make_rectangle(1.0, 1.0, 2.0, 3.0, {"b.bottom", "b.right", "b.top", "b.left"});
    const Region_2d notch  = combine(Region_operation::difference, a, slot);
    expect_valid(notch);
    EXPECT_EQ(get_name_at(notch, {1.0, 1.5}), "b.left");
    EXPECT_EQ(get_name_at(notch, {1.5, 1.0}), "b.bottom");
    EXPECT_EQ(get_name_at(notch, {2.0, 1.5}), "b.right");
    EXPECT_EQ(get_name_at(notch, {0.5, 2.0}), "a.top");
    EXPECT_EQ(get_name_at(notch, {3.0, 2.0}), "a.top");
    EXPECT_EQ(get_name_at(notch, {4.0, 1.0}), "a.right");
    EXPECT_EQ(get_name_lengths(notch).size(), 7u); // b.top is gone
    EXPECT_EQ(notch.get_names().size(), 7u);

    const Region_2d hole = combine(Region_operation::difference, a, make_named_rectangle(1.0, 0.5, 2.0, 1.0, "hole"));
    EXPECT_EQ(get_name_lengths(hole)["hole"], 3.0);

    // Collinear edges that become one line keep the point between two names, and lose it between equal ones.
    const Region_2d other = combine(Region_operation::union_, a, make_rectangle(4.0, 0.0, 6.0, 2.0, {"c.bottom", "c.right", "c.top", "c.left"}));
    expect_valid(other);
    EXPECT_EQ(other.get_points().size(), 6u);
    EXPECT_EQ(get_name_at(other, {2.0, 0.0}), "a.bottom");
    EXPECT_EQ(get_name_at(other, {5.0, 0.0}), "c.bottom");
    EXPECT_EQ(get_name_at(other, {5.0, 2.0}), "c.top");
    const Region_2d same = combine(Region_operation::union_, a, make_rectangle(4.0, 0.0, 6.0, 2.0, {"a.bottom", "c.right", "a.top", "c.left"}));
    EXPECT_EQ(same.get_points().size(), 4u);
    EXPECT_EQ(get_name_at(same, {3.0, 0.0}), "a.bottom");

    // Where edges lie on each other a wins, and a name wins over none.
    const Region_2d overlap = combine(Region_operation::union_, a, make_rectangle(3.0, 0.0, 6.0, 2.0, {"c.bottom", "c.right", "c.top", "c.left"}));
    EXPECT_EQ(get_name_at(overlap, {2.0, 0.0}), "a.bottom");
    EXPECT_EQ(get_name_at(overlap, {5.0, 0.0}), "c.bottom");
    const Region_2d plain = combine(Region_operation::union_, make_rectangle(0.0, 0.0, 4.0, 2.0), make_rectangle(3.0, 0.0, 6.0, 2.0, {"c.bottom", "", "", ""}));
    EXPECT_EQ(get_name_at(plain, {1.5, 0.0}), "");
    EXPECT_EQ(get_name_at(plain, {4.5, 0.0}), "c.bottom");

    // Slanted edges whose crossing is rounded
    const Region_2d kite  = make_region({{0.1, 0.0}, {5.3, 1.7}, {2.9, 4.1}}, {"k0", "k1", "k2"});
    const Region_2d star  = combine(Region_operation::xor_, kite, make_region({{0.0, 3.3}, {1.9, 0.1}, {5.9, 2.3}}, {"s0", "s1", "s2"}));
    expect_valid(star);
    const std::map<std::string, double> lengths = get_name_lengths(star);
    EXPECT_EQ(lengths.size(), 6u);
    EXPECT_NEAR(lengths.at("k0"), glm::length(glm::dvec2{5.2, 1.7}), 1e-4);
    EXPECT_NEAR(lengths.at("s1"), glm::length(glm::dvec2{4.0, 2.2}), 1e-4);
}

TEST(Region_2d, names_through_offsets_and_corners)
{
    const Region_2d a     = make_rectangle(0.0, 0.0, 4.0, 2.0, {"bottom", "right", "top", "left"});
    const Region_2d grown = offset(a, 0.5, Region_join::round);
    EXPECT_EQ(get_name_at(grown, {2.0, -0.5}), "bottom");
    EXPECT_EQ(get_name_at(grown, {4.5, 1.0}), "right");
    std::map<std::string, double> lengths = get_name_lengths(grown);
    EXPECT_EQ(lengths.at("bottom"), 4.0);
    EXPECT_NEAR(lengths.at(""), std::numbers::pi, 0.01); // the joins have no name
    const Region_2d shrunk = offset(a, -0.5, Region_join::miter);
    EXPECT_EQ(get_name_at(shrunk, {2.0, 0.5}), "bottom");
    EXPECT_EQ(get_name_at(shrunk, {0.5, 1.0}), "left");
    EXPECT_EQ(get_name_lengths(shrunk).size(), 4u);
    lengths = get_name_lengths(offset(a, 0.5, Region_join::bevel));
    EXPECT_NEAR(lengths.at(""), 4.0 * std::sqrt(0.5), 1e-5);

    Region_2d            result;
    Region_corner_report report;
    ASSERT_EQ(region_fillet(a, {.size = 0.5}, result, report), Region_status::ok);
    lengths = get_name_lengths(result);
    EXPECT_EQ(lengths.at("bottom"), 3.0);
    EXPECT_EQ(lengths.at("left"), 1.0);
    EXPECT_NEAR(lengths.at(""), std::numbers::pi, 0.01);
    ASSERT_EQ(region_chamfer(a, {.size = 0.5}, result, report), Region_status::ok);
    EXPECT_EQ(get_name_at(result, {2.0, 2.0}), "top");
    EXPECT_EQ(get_name_at(result, {0.25, 0.25}), "");
}

TEST(Region_2d, directions)
{
    EXPECT_EQ(region_direction(0.0),   glm::dvec2(1.0, 0.0));
    EXPECT_EQ(region_direction(0.25),  glm::dvec2(0.0, 1.0));
    EXPECT_EQ(region_direction(-0.25), glm::dvec2(0.0, -1.0));
    EXPECT_EQ(region_direction(7.5),   glm::dvec2(-1.0, 0.0));
    for (int i = -1000; i < 1000; ++i) {
        const double     turns     = static_cast<double>(i) / 700.0;
        const glm::dvec2 direction = region_direction(turns);
        EXPECT_NEAR(direction.x, std::cos(turns * 2.0 * std::numbers::pi), 4e-15);
        EXPECT_NEAR(direction.y, std::sin(turns * 2.0 * std::numbers::pi), 4e-15);
    }
    EXPECT_TRUE(std::isnan(region_direction(std::numeric_limits<double>::infinity()).x));

    std::vector<glm::dvec2> points;
    for (const double chord_error : {0.1, 0.01, 0.0001}) {
        ASSERT_EQ(region_ellipse_points({1.0, 2.0}, {3.0, 2.0}, chord_error, points), Region_status::ok);
        for (std::size_t i = 0; i < points.size(); ++i) {
            const glm::dvec2 middle = (0.5 * (points[i] + points[(i + 1) % points.size()])) - glm::dvec2{1.0, 2.0};
            EXPECT_NEAR(glm::length((points[i] - glm::dvec2{1.0, 2.0}) / glm::dvec2{3.0, 2.0}), 1.0, 1e-14);
            EXPECT_GE(glm::length(middle / glm::dvec2{3.0, 2.0}), 1.0 - (chord_error / 3.0));
        }
    }
    EXPECT_EQ(region_ellipse_points({0.0, 0.0}, {1.0, 0.0}, 0.1, points), Region_status::bad_parameter);
    EXPECT_EQ(region_ellipse_points({0.0, 0.0}, {1.0, 1.0}, 0.0, points), Region_status::bad_parameter);
}

// The corner at (2, 1) lies on the slanted edge of a, and the crossing further along that edge is rounded.
TEST(Region_2d, corner_on_an_edge_beside_a_rounded_crossing)
{
    const Region_2d a = make_region({{0.0, 0.0}, {4.0, 2.0}, {0.0, 4.0}}, {"a", "", ""});
    for (int k = 0; k < 200; ++k) {
        const double          x            = 0.001 * static_cast<double>(k);
        const Region_polyline triangles[2] = {
            {.points = {{2.0, 1.0}, {2.0, 2.0}, {1.0, 2.0}}, .edge_names = {}},
            {.points = {{3.0 + x, 0.0}, {3.9, 0.0}, {3.1 + x, 3.0}}, .edge_names = {}}
        };
        Region_2d b;
        ASSERT_EQ(region_from_polylines(triangles, Region_fill_rule::nonzero, b), Region_status::ok);
        for (const Region_operation operation : {Region_operation::union_, Region_operation::difference, Region_operation::intersection, Region_operation::xor_}) {
            const Region_2d result = combine(operation, a, b);
            expect_valid(result);
            if (operation == Region_operation::xor_) {
                EXPECT_NEAR(get_name_lengths(result)["a"], std::sqrt(20.0), 1e-5) << k;
            }
        }
    }
}

// A curve that shrinks keeps its points and names; a bore that shrinks can get extra edges of a unit or so.
TEST(Region_2d, offset_of_concave_curves)
{
    for (const double chord_error : {0.001, 0.0001}) {
        for (const double delta : {0.0001, 0.002, 0.5}) {
            const Region_2d disc  = make_circle({0.0, 0.0}, 4.0, chord_error, "bore");
            const Region_2d plate = combine(Region_operation::difference, make_named_rectangle(-9.0, -9.0, 9.0, 9.0, "side"), disc);
            for (const Region_join join : {Region_join::miter, Region_join::round, Region_join::bevel}) {
                const Region_2d shrunk_disc = offset(disc, -delta, join, chord_error);
                EXPECT_EQ(shrunk_disc.get_points().size(), disc.get_points().size());
                EXPECT_FALSE(get_name_lengths(shrunk_disc).contains(""));
                Region_2d            shrunk_bore;
                std::vector<int32_t> sources;
                ASSERT_EQ(region_offset(plate, {.delta = delta, .join = join, .chord_error = chord_error}, shrunk_bore, &sources), Region_status::ok);
                expect_valid(shrunk_bore);
                ASSERT_EQ(shrunk_bore.get_loops().size(), 2u);
                const Region_loop&     bore = shrunk_bore.get_loops()[1];
                std::map<int32_t, int> long_edges;
                for (uint32_t i = 0; i < bore.point_count; ++i) {
                    const glm::dvec2 p = region_to_meters(shrunk_bore.get_points()[bore.first_point + i]);
                    const glm::dvec2 q = region_to_meters(shrunk_bore.get_points()[bore.first_point + ((i + 1) % bore.point_count)]);
                    if (glm::length(q - p) > (2.0 * unit)) {
                        ++long_edges[sources[bore.first_point + i]];
                        EXPECT_EQ(shrunk_bore.get_edge_name(bore.first_point + i), "bore");
                    }
                }
                EXPECT_EQ(long_edges.size(), disc.get_points().size());
                EXPECT_FALSE(long_edges.contains(region_no_source));
            }
        }
    }

    // A rounded crossing at a shallow corner left the edge after it without a name.
    const Region_2d shape = make_region(
        {
            {-1447287 * unit, 1136900 * unit}, {-931503 * unit, 258764 * unit},  {-1248175 * unit, -1304763 * unit},
            {184209 * unit, -1426909 * unit},  {2204290 * unit, -1605298 * unit}, {1071394 * unit, 455140 * unit},
            {2446650 * unit, 2360151 * unit},  {582537 * unit, 3101732 * unit},   {-420881 * unit, 1293153 * unit}
        },
        {"0", "1", "2", "3", "4", "5", "6", "7", "8"}
    );
    const Region_2d grown = offset(shape, 0.015008013586211042, Region_join::miter);
    EXPECT_EQ(grown.get_points().size(), 9u);
    EXPECT_EQ(get_name_lengths(grown).size(), 9u);
    EXPECT_FALSE(get_name_lengths(grown).contains(""));
}

// What a taper relies on: shrinking with miters pairs the outlines edge by edge.
TEST(Region_2d, shrunk_outline_has_equal_loops)
{
    const Region_2d plate = combine(
        Region_operation::difference,
        make_region({{-3.0, -2.5}, {3.0, -2.5}, {3.0, 0.0}, {2.0, 0.5}, {3.0, 2.5}, {-3.0, 2.0}}),
        make_circle({-0.3, 0.1}, 1.1, 0.0005)
    );
    for (const double delta : {-0.0001, -0.003, -0.05, -0.3}) {
        Region_2d            result;
        std::vector<int32_t> sources;
        ASSERT_EQ(region_offset(plate, {.delta = delta, .miter_limit = 20.0}, result, &sources), Region_status::ok);
        expect_valid(result);
        ASSERT_EQ(result.get_loops().size(), plate.get_loops().size());
        ASSERT_EQ(result.get_points().size(), plate.get_points().size());
        for (std::size_t loop_index = 0; loop_index < plate.get_loops().size(); ++loop_index) {
            const Region_loop& loop  = result.get_loops()[loop_index];
            const uint32_t     first = plate.get_loops()[loop_index].first_point;
            for (uint32_t i = 0; i < loop.point_count; ++i) {
                const int32_t source = sources[loop.first_point + i];
                ASSERT_NE(source, region_no_source);
                const uint32_t position = static_cast<uint32_t>(source) - first;
                EXPECT_EQ(sources[loop.first_point + ((i + 1) % loop.point_count)], static_cast<int32_t>(first + ((position + 1) % loop.point_count)));
            }
        }
    }
}

// A point that only ends a name stays, and both parts keep theirs.
TEST(Region_2d, offset_keeps_points_between_names)
{
    const Region_2d shape = make_region({{0.0, 0.0}, {1.0, 0.3}, {3.0, 0.9}, {3.0, 2.0}, {0.0, 2.0}}, {"a", "b", "", "", ""});
    for (const Region_join join : {Region_join::miter, Region_join::round, Region_join::bevel}) {
        for (const double delta : {0.1, -0.1}) {
            const std::map<std::string, double> lengths = get_name_lengths(offset(shape, delta, join));
            EXPECT_NEAR(lengths.at("a"), std::sqrt(1.09), 0.14);
            EXPECT_NEAR(lengths.at("b"), std::sqrt(4.36), 0.16);
        }
    }
}

TEST(Region_2d, joins_between_equal_names)
{
    const Region_2d      square = make_rectangle(0.0, 0.0, 2.0, 2.0, {"a", "a", "b", ""});
    Region_2d            result;
    Region_corner_report report;
    for (const Region_join join : {Region_join::round, Region_join::bevel}) {
        const double                  join_length = (join == Region_join::round) ? (0.25 * std::numbers::pi) : (0.5 * std::sqrt(2.0));
        std::map<std::string, double> lengths     = get_name_lengths(offset(square, 0.5, join));
        EXPECT_NEAR(lengths["a"], 4.0 + join_length, 0.01);
        EXPECT_NEAR(lengths["b"], 2.0, 1e-5);
        EXPECT_NEAR(lengths[""],  2.0 + (3.0 * join_length), 0.03);
    }
    ASSERT_EQ(region_fillet(square, {.size = 0.5}, result, report), Region_status::ok);
    EXPECT_NEAR(get_name_lengths(result)["a"], 2.0 + (0.25 * std::numbers::pi), 0.01);
    ASSERT_EQ(region_chamfer(square, {.size = 0.5}, result, report), Region_status::ok);
    EXPECT_NEAR(get_name_lengths(result)["a"], 2.0 + (0.5 * std::sqrt(2.0)), 1e-5);
}

TEST(Region_2d, offset_gives_source_edges)
{
    // The least point of the slanted outline is another corner after the offset.
    const Region_2d shape = combine(
        Region_operation::difference,
        make_region({{0.0, 0.0}, {4.0, -3.0}, {4.5, 3.0}, {0.001, 1.0}}),
        make_rectangle(2.0, 0.0, 3.0, 1.0)
    );
    const std::span<const Region_point> points = shape.get_points();
    for (const Region_join join : {Region_join::miter, Region_join::round, Region_join::bevel}) {
        for (const double delta : {0.3, -0.2, 0.0}) {
            Region_2d            result;
            std::vector<int32_t> sources;
            ASSERT_EQ(region_offset(shape, {.delta = delta, .join = join}, result, &sources), Region_status::ok);
            ASSERT_EQ(sources.size(), result.get_points().size());
            std::set<int32_t> found;
            for (const Region_loop& loop : result.get_loops()) {
                for (uint32_t i = 0; i < loop.point_count; ++i) {
                    const int32_t source = sources[loop.first_point + i];
                    if (source == region_no_source) {
                        EXPECT_NE(join, Region_join::miter);
                        continue;
                    }
                    EXPECT_TRUE(found.insert(source).second);
                    // The source edge is parallel, at the distance of the offset.
                    const uint32_t   source_index = static_cast<uint32_t>(source);
                    const uint32_t   first        = (source_index < 4) ? 0 : 4; // both loops have four points
                    const glm::dvec2 a            = region_to_meters(points[source_index]);
                    const glm::dvec2 b            = region_to_meters(points[first + ((source_index - first + 1) % 4)]);
                    const glm::dvec2 p            = region_to_meters(result.get_points()[loop.first_point + i]);
                    const glm::dvec2 q            = region_to_meters(result.get_points()[loop.first_point + ((i + 1) % loop.point_count)]);
                    const glm::dvec2 normal       = glm::dvec2{b.y - a.y, a.x - b.x} / glm::length(b - a);
                    EXPECT_NEAR(glm::dot(p - a, normal), delta, 1e-5);
                    EXPECT_NEAR(glm::dot(q - a, normal), delta, 1e-5);
                    EXPECT_GT(glm::dot(q - p, b - a), 0.0);
                }
            }
            EXPECT_EQ(found.size(), points.size());
        }
    }

    // Named joins have no source edge; untouched on a refusal.
    Region_2d            result;
    std::vector<int32_t> sources;
    ASSERT_EQ(region_offset(make_named_rectangle(0.0, 0.0, 1.0, 1.0, "side"), {.delta = 0.1, .join = Region_join::bevel}, result, &sources), Region_status::ok);
    EXPECT_EQ(std::count(sources.begin(), sources.end(), region_no_source), 4);
    const std::vector<int32_t> before = sources;
    EXPECT_EQ(region_offset(shape, {.delta = 1e7}, result, &sources), Region_status::out_of_range);
    EXPECT_EQ(sources, before);
}

TEST(Region_2d, shared_points)
{
    std::vector<uint32_t> first_index;
    EXPECT_EQ(region_shared_points(Region_2d{}, first_index), 0u);
    EXPECT_TRUE(first_index.empty());
    EXPECT_EQ(region_shared_points(make_rectangle(0.0, 0.0, 1.0, 1.0), first_index), 0u);
    EXPECT_EQ(first_index, (std::vector<uint32_t>{0, 1, 2, 3}));
    const Region_2d corners = combine(Region_operation::union_, make_rectangle(0.0, 0.0, 1.0, 1.0), make_rectangle(1.0, 1.0, 2.0, 2.0));
    EXPECT_EQ(region_shared_points(corners, first_index), 1u);
    EXPECT_EQ(first_index, (std::vector<uint32_t>{0, 1, 2, 3, 2, 5, 6, 7}));
}

// doc/erhe/region_2d.md "Snapping"
TEST(Region_2d, edges_snap_to_points_within_a_unit)
{
    const auto get_shared_count = [](const double distance) -> uint32_t { // of a rectangle and a triangle with its tip beside an edge
        const Region_2d below = make_rectangle(0.0, 0.0, 4.0, 1.0);
        const Region_2d above = make_region({{2.0, 1.0 + (distance * unit)}, {3.0, 2.0}, {1.0, 2.0}});
        const Region_2d result = combine(Region_operation::union_, below, above);
        expect_valid(result);
        std::vector<uint32_t> first_index;
        return region_shared_points(result, first_index);
    };
    EXPECT_EQ(get_shared_count(0.0),  1u);
    EXPECT_EQ(get_shared_count(1.0),  1u);
    EXPECT_EQ(get_shared_count(-1.0), 1u);
    EXPECT_EQ(get_shared_count(2.0),  0u);

    // Slits and slivers a unit wide close to nothing, without an edge left over.
    Region_2d sliver;
    EXPECT_EQ(region_from_polyline({.points = {{1.0, 0.5}, {1.0 + unit, 0.2}, {1.0 + unit, 0.7}, {1.0, 0.8}}, .edge_names = {}}, sliver), Region_status::no_area);
    const Region_2d left  = make_rectangle(0.0, 0.0, 1.0, 1.0);
    const Region_2d right = make_rectangle(1.0 + unit, 0.0, 2.0, 1.0);
    const Region_2d both = combine(Region_operation::union_, left, right);
    expect_valid(both);
    EXPECT_NEAR(region_area(both), 2.0, 2.0 * unit);
    expect_valid(combine(Region_operation::xor_, left, make_rectangle(0.0, unit, 1.0, 1.0 + unit)));

    // No edge moves farther than a unit, and the rounding of a crossing adds less than one.
    std::mt19937 random{41};
    for (int round = 0; round < 60; ++round) {
        Region_2d a;
        Region_2d b;
        if (!make_random_region(random, 20, 0.005, a) || !make_random_region(random, 20, 0.005, b)) {
            continue;
        }
        Region_2d result;
        if (region_boolean(Region_operation::xor_, a, b, result) != Region_status::ok) {
            continue;
        }
        expect_valid(result);
        for (const Region_point& point : result.get_points()) {
            double least = 1e9;
            for (const Region_2d* region : {&a, &b}) {
                for (const Region_loop& loop : region->get_loops()) {
                    for (uint32_t i = 0; i < loop.point_count; ++i) {
                        const glm::dvec2 p = region_to_meters(region->get_points()[loop.first_point + i]);
                        const glm::dvec2 q = region_to_meters(region->get_points()[loop.first_point + ((i + 1) % loop.point_count)]);
                        const glm::dvec2 x = region_to_meters(point);
                        const double     t = std::clamp(glm::dot(x - p, q - p) / glm::dot(q - p, q - p), 0.0, 1.0);
                        least = std::min(least, glm::length(x - (p + (t * (q - p)))));
                    }
                }
            }
            EXPECT_LT(least, 1.75 * unit) << round;
        }
    }
}

// The crossings in a result are rounded, so they lie beside the edges of the operands.
TEST(Region_2d, result_is_combined_with_its_operand_again)
{
    std::mt19937 random{43};
    for (const double size : {10.0, 0.1}) {
        int unstable_count = 0;
        for (int round = 0; round < 100; ++round) {
            const Region_2d a = make_region(make_random_points(random, 20, size));
            const Region_2d b = make_region(make_random_points(random, 20, size), std::vector<std::string>(20, "b"));
            for (const Region_operation operation : {Region_operation::union_, Region_operation::difference, Region_operation::intersection, Region_operation::xor_}) {
                const Region_2d result = combine(operation, a, b);
                if (operation != Region_operation::difference) {
                    EXPECT_EQ(result, combine(operation, b, a)) << round;
                }
                const Region_2d once    = combine(Region_operation::union_, result, b);
                const Region_2d twice   = combine(Region_operation::union_, once, b);
                const Region_2d without = combine(Region_operation::difference, result, b);
                expect_valid(once);
                expect_valid(without);
                unstable_count += (twice == once) ? 0 : 1;
                const double tolerance = 4000.0 * size * unit;
                EXPECT_NEAR(region_area(once), region_area(result) + region_area(combine(Region_operation::difference, b, result)), tolerance);
                if (operation == Region_operation::difference) {
                    EXPECT_NEAR(region_area(without), region_area(result), tolerance);
                    EXPECT_NEAR(region_area(once), region_area(combine(Region_operation::union_, a, b)), tolerance);
                    // Each edge along b keeps the name, also where the edges of both were bent.
                    EXPECT_NEAR(get_name_lengths(once)["b"], get_name_lengths(combine(Region_operation::union_, a, b))["b"], tolerance / size);
                }
            }
        }
        EXPECT_LE(unstable_count, (size < 1.0) ? 8 : 0); // a point of the result within a unit of another of its edges snaps later
    }
}

namespace {

enum class Hash_content : unsigned int {
    without_offsets = 0,
    with_offsets
};

// The bits of a chain of operations
auto get_chain_hash(const Hash_content content) -> uint64_t
{
    uint64_t   hash = 14695981039346656037u;
    const auto add  = [&hash](const Region_2d& region) {
        for (const Region_point& point : region.get_points()) {
            for (const int64_t value : {point.x, point.y}) {
                hash = (hash ^ static_cast<uint64_t>(value)) * 1099511628211u;
            }
        }
        for (const int32_t name : region.get_edge_names()) {
            hash = (hash ^ static_cast<uint64_t>(static_cast<uint32_t>(name))) * 1099511628211u;
        }
    };
    std::mt19937 random{5};
    for (int round = 0; round < 12; ++round) {
        const std::vector<glm::dvec2> points = make_random_points(random, 15, 10.0);
        Region_2d region = combine(Region_operation::xor_, make_region(points, std::vector<std::string>(15, "a")), make_circle({0.3, 0.7}, 3.1, 0.002, "b"));
        add(region);
        Region_corner_report report;
        if (content == Hash_content::with_offsets) {
            EXPECT_EQ(region_offset(region, {.delta = 0.137, .join = Region_join::round}, region), Region_status::ok);
            add(region);
        }
        EXPECT_EQ(region_fillet(region, {.size = 0.071}, region, report), Region_status::ok);
        add(region);
        const glm::dvec2 direction = 1.1 * region_direction(0.123);
        EXPECT_EQ(region_transform(region, {.x_axis = direction, .y_axis = {direction.y, -direction.x}}, region), Region_status::ok);
        EXPECT_EQ(region_simplify(region, 0.0123, region), Region_status::ok);
        add(region);
    }
    return hash;
}

void expect_equal_chain_hash_on_threads(const Hash_content content, const uint64_t expected)
{
    std::vector<uint64_t>    hashes(8, 0);
    std::vector<std::thread> threads;
    for (uint64_t& hash : hashes) {
        threads.emplace_back([&hash, content]() { hash = get_chain_hash(content); });
    }
    for (std::thread& thread : threads) {
        thread.join();
    }
    for (const uint64_t hash : hashes) {
        EXPECT_EQ(hash, expected);
    }
}

} // anonymous namespace

// As first computed; another platform has to give the same.
TEST(Region_2d, equal_bits_on_every_platform_and_thread)
{
    const uint64_t expected = get_chain_hash(Hash_content::without_offsets);
    EXPECT_EQ(expected, 11991524851248726356u);
    expect_equal_chain_hash_on_threads(Hash_content::without_offsets, expected);
}

// Offsets may differ between platforms (doc/erhe/region_2d.md "Repeatability").
TEST(Region_2d, offsets_are_equal_on_every_thread_and_call)
{
    const uint64_t expected = get_chain_hash(Hash_content::with_offsets);
    EXPECT_EQ(get_chain_hash(Hash_content::with_offsets), expected);
    expect_equal_chain_hash_on_threads(Hash_content::with_offsets, expected);
}
