#pragma once

#include "erhe_geometry/region_2d.hpp"

#include <gtest/gtest.h>

#include <cstdint>
#include <random>
#include <string>
#include <vector>

namespace region_test {

using erhe::geometry::Region_2d;
using erhe::geometry::Region_operation;
using erhe::geometry::Region_point;
using erhe::geometry::Region_polyline;
using erhe::geometry::Region_status;

constexpr double unit = 1.0 / erhe::geometry::region_units_per_meter;

inline auto make_region(const std::vector<glm::dvec2>& points, const std::vector<std::string>& edge_names = {}) -> Region_2d
{
    Region_2d region;
    EXPECT_EQ(erhe::geometry::region_from_polyline(Region_polyline{.points = points, .edge_names = edge_names}, region), Region_status::ok);
    return region;
}

// Edges: bottom, right, top, left
inline auto make_rectangle(const double x0, const double y0, const double x1, const double y1, const std::vector<std::string>& edge_names = {}) -> Region_2d
{
    return make_region({{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}}, edge_names);
}

inline auto make_named_rectangle(const double x0, const double y0, const double x1, const double y1, const std::string& name) -> Region_2d
{
    return make_rectangle(x0, y0, x1, y1, {name, name, name, name});
}

inline auto make_circle(const glm::dvec2& center, const double radius, const double chord_error, const std::string& name = {}) -> Region_2d
{
    std::vector<glm::dvec2> points;
    EXPECT_EQ(erhe::geometry::region_ellipse_points(center, glm::dvec2{radius}, chord_error, points), Region_status::ok);
    return make_region(points, name.empty() ? std::vector<std::string>{} : std::vector<std::string>(points.size(), name));
}

inline auto combine(const Region_operation operation, const Region_2d& a, const Region_2d& b) -> Region_2d
{
    Region_2d region;
    EXPECT_EQ(erhe::geometry::region_boolean(operation, a, b, region), Region_status::ok);
    return region;
}

// A closed curve that crosses itself often. The same on every platform.
inline auto make_random_points(std::mt19937& random, const int count, const double size) -> std::vector<glm::dvec2>
{
    std::vector<glm::dvec2> points;
    for (int i = 0; i < count; ++i) {
        const double x = static_cast<double>(random()) / 4294967296.0;
        const double y = static_cast<double>(random()) / 4294967296.0;
        points.emplace_back(size * (x - 0.5), size * (y - 0.5));
    }
    return points;
}

// False: refused, which is right only where points and crossings are about a unit apart.
inline auto make_random_region(std::mt19937& random, const int count, const double size, Region_2d& out_region) -> bool
{
    const std::vector<glm::dvec2> points = make_random_points(random, count, size);
    const Region_status           status = erhe::geometry::region_from_polyline(
        Region_polyline{.points = points, .edge_names = std::vector<std::string>(points.size(), "edge")}, out_region
    );
    EXPECT_TRUE((status == Region_status::ok) || ((size < 0.01) && ((status == Region_status::self_intersection) || (status == Region_status::no_area))));
    return status == Region_status::ok;
}

// The rules of doc/erhe/region_2d.md "Region", tested pair by pair.
void expect_valid(const Region_2d& region);

} // namespace region_test
