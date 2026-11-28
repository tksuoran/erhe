#include "erhe_terrain/terrain_raycast.hpp"
#include "erhe_terrain/terrain_data.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace erhe::terrain {

auto c_str(const Ray_face face) -> const char*
{
    switch (face) {
        case Ray_face::front: return "front";
        case Ray_face::back:  return "back";
        default:              return "?";
    }
}

namespace {

// Barycentric slack, so a ray through a shared triangle edge hits one of the two triangles.
constexpr double c_edge_slack = 1.0e-9;

constexpr double c_no_time = std::numeric_limits<double>::infinity();

class Ray
{
public:
    glm::dvec3 origin;
    glm::dvec3 direction; // unit length
};

// Two sided Moller-Trumbore; out_t is the distance along the unit direction.
auto intersect_triangle(const Ray& ray, const glm::dvec3& a, const glm::dvec3& b, const glm::dvec3& c, double& out_t) -> bool
{
    const glm::dvec3 e1  = b - a;
    const glm::dvec3 e2  = c - a;
    const glm::dvec3 p   = glm::cross(ray.direction, e2);
    const double     det = glm::dot(e1, p);
    if (det == 0.0) {
        return false;
    }
    const double     inverse = 1.0 / det;
    const glm::dvec3 to_ray  = ray.origin - a;
    const double     u       = glm::dot(to_ray, p) * inverse;
    if ((u < -c_edge_slack) || (u > (1.0 + c_edge_slack))) {
        return false;
    }
    const glm::dvec3 q = glm::cross(to_ray, e1);
    const double     v = glm::dot(ray.direction, q) * inverse;
    if ((v < -c_edge_slack) || ((u + v) > (1.0 + c_edge_slack))) {
        return false;
    }
    out_t = glm::dot(e2, q) * inverse;
    return true;
}

class Cell_hit
{
public:
    double     t{c_no_time};
    glm::dvec3 normal{0.0, 1.0, 0.0};
};

// The heights of quad corners 00, 10, 01, 11; false when the quad does not exist.
auto get_quad_heights(
    const Terrain_data& terrain,
    const Region&       region,
    const glm::ivec2    region_first,
    const glm::ivec2    quad,
    std::array<float, 4>& out_heights
) -> bool
{
    const glm::ivec2 local = quad - region_first;
    const int        size  = region.get_size();
    if ((local.x < (size - 1)) && (local.y < (size - 1))) {
        out_heights[0] = region.get_height(local.x,     local.y    );
        out_heights[1] = region.get_height(local.x + 1, local.y    );
        out_heights[2] = region.get_height(local.x,     local.y + 1);
        out_heights[3] = region.get_height(local.x + 1, local.y + 1);
        return true;
    }
    const std::array<glm::ivec2, 4> corners{glm::ivec2{0, 0}, glm::ivec2{1, 0}, glm::ivec2{0, 1}, glm::ivec2{1, 1}};
    for (std::size_t corner = 0; corner < 4; ++corner) {
        const float* const height = terrain.find_sample(quad + corners[corner]);
        if (height == nullptr) {
            return false;
        }
        out_heights[corner] = *height;
    }
    return true;
}

// Tests the two triangles of a quad, the split of get_height() and the chunk mesh: (00, 01, 11) and (00, 11, 10).
void test_quad(
    const Terrain_data& terrain,
    const Region&       region,
    const glm::ivec2    region_first,
    const glm::ivec2    quad,
    const Ray&          ray,
    const double        t_limit,
    Cell_hit&           in_out_hit
)
{
    std::array<float, 4> heights{};
    if (!get_quad_heights(terrain, region, region_first, quad, heights)) {
        return;
    }
    const double     spacing = static_cast<double>(terrain.get_sample_spacing());
    const double     x0      = static_cast<double>(quad.x) * spacing;
    const double     z0      = static_cast<double>(quad.y) * spacing;
    const glm::dvec3 p00{x0,           static_cast<double>(heights[0]), z0          };
    const glm::dvec3 p10{x0 + spacing, static_cast<double>(heights[1]), z0          };
    const glm::dvec3 p01{x0,           static_cast<double>(heights[2]), z0 + spacing};
    const glm::dvec3 p11{x0 + spacing, static_cast<double>(heights[3]), z0 + spacing};
    const std::array<std::array<const glm::dvec3*, 3>, 2> triangles{{{&p00, &p01, &p11}, {&p00, &p11, &p10}}};
    for (const std::array<const glm::dvec3*, 3>& triangle : triangles) {
        double t = 0.0;
        if (!intersect_triangle(ray, *triangle[0], *triangle[1], *triangle[2], t)) {
            continue;
        }
        if ((t < 0.0) || (t > t_limit) || (t >= in_out_hit.t)) {
            continue;
        }
        in_out_hit.t      = t;
        in_out_hit.normal = glm::normalize(glm::cross(*triangle[1] - *triangle[0], *triangle[2] - *triangle[0]));
    }
}

// The time the ray crosses the next grid line after cell index `cell` along one axis; infinity when it does not move.
auto next_line_time(const double origin, const double direction, const int cell, const double spacing) -> double
{
    if (direction == 0.0) {
        return c_no_time;
    }
    const int    line     = (direction > 0.0) ? (cell + 1) : cell;
    const double position = static_cast<double>(line) * spacing;
    return (position - origin) / direction;
}

// Walks the quads of one region the ray crosses in (x, z), in order, and stops at the first quad with a hit.
void walk_region(
    const Terrain_data& terrain,
    const glm::ivec2    region_coordinate,
    const Region&       region,
    const Ray&          ray,
    const double        t_limit,
    Cell_hit&           in_out_hit
)
{
    const double     spacing      = static_cast<double>(terrain.get_sample_spacing());
    const int        size         = region.get_size();
    const glm::ivec2 region_first = region_coordinate * size;
    const glm::ivec2 quad_last    = region_first + glm::ivec2{size - 1, size - 1};

    // The region's quads span its first sample to the first sample of the next region.
    double t_enter = 0.0;
    double t_exit  = t_limit;
    const std::array<double, 2> origin   {ray.origin.x,    ray.origin.z};
    const std::array<double, 2> direction{ray.direction.x, ray.direction.z};
    const std::array<int, 2>    first    {region_first.x,  region_first.y};
    for (std::size_t axis = 0; axis < 2; ++axis) {
        const double low  = static_cast<double>(first[axis]) * spacing;
        const double high = static_cast<double>(first[axis] + size) * spacing;
        if (direction[axis] == 0.0) {
            if ((origin[axis] < low) || (origin[axis] > high)) {
                return;
            }
            continue;
        }
        const double ta = (low  - origin[axis]) / direction[axis];
        const double tb = (high - origin[axis]) / direction[axis];
        t_enter = std::max(t_enter, std::min(ta, tb));
        t_exit  = std::min(t_exit,  std::max(ta, tb));
    }
    if (t_enter > t_exit) {
        return;
    }

    // An axis the ray does not move along keeps its cell; on a grid line the quads on both sides touch the ray.
    const glm::dvec3 start = ray.origin + (ray.direction * t_enter);
    glm::ivec2 cell{0, 0};
    glm::ivec2 also_before{0, 0};
    const std::array<double, 2> start_xz{start.x, start.z};
    const std::array<int, 2>    last    {quad_last.x, quad_last.y};
    for (std::size_t axis = 0; axis < 2; ++axis) {
        const double grid  = start_xz[axis] / spacing;
        const double floor = std::floor(grid);
        // Clamped in double before the cast; a parallel axis may lie one past the region (the line on its far side).
        const double low   = static_cast<double>(first[axis]);
        const double high  = static_cast<double>(last[axis]) + ((direction[axis] != 0.0) ? 0.0 : 1.0);
        if ((direction[axis] == 0.0) && (grid == floor)) {
            also_before[static_cast<glm::length_t>(axis)] = 1;
        }
        cell[static_cast<glm::length_t>(axis)] = static_cast<int>(std::clamp(floor, low, high));
    }
    const auto in_region = [&](const glm::ivec2 quad) -> bool {
        return (quad.x >= region_first.x) && (quad.x <= quad_last.x) && (quad.y >= region_first.y) && (quad.y <= quad_last.y);
    };

    const double t_before = in_out_hit.t;
    for (;;) {
        for (int bz = 0; bz <= also_before.y; ++bz) {
            for (int bx = 0; bx <= also_before.x; ++bx) {
                const glm::ivec2 quad = cell - glm::ivec2{bx, bz};
                if (in_region(quad)) {
                    test_quad(terrain, region, region_first, quad, ray, t_limit, in_out_hit);
                }
            }
        }
        // A quad's triangles lie inside the quad in (x, z), so no later quad has a nearer hit.
        if (in_out_hit.t != t_before) {
            return;
        }
        const double t_x = next_line_time(origin[0], direction[0], cell.x, spacing);
        const double t_z = next_line_time(origin[1], direction[1], cell.y, spacing);
        if ((t_x == c_no_time) && (t_z == c_no_time)) {
            return;
        }
        if (t_x <= t_z) {
            if (t_x > t_exit) {
                return;
            }
            cell.x += (direction[0] > 0.0) ? 1 : -1;
            if ((cell.x < region_first.x) || (cell.x > quad_last.x)) {
                return;
            }
        } else {
            if (t_z > t_exit) {
                return;
            }
            cell.y += (direction[1] > 0.0) ? 1 : -1;
            if ((cell.y < region_first.y) || (cell.y > quad_last.y)) {
                return;
            }
        }
    }
}

}

auto intersect_ray(const Terrain_data& terrain, const glm::vec3 origin, const glm::vec3 direction, const float max_distance) -> std::optional<Ray_hit>
{
    const bool finite =
        std::isfinite(origin.x) && std::isfinite(origin.y) && std::isfinite(origin.z) &&
        std::isfinite(direction.x) && std::isfinite(direction.y) && std::isfinite(direction.z);
    if (!finite || std::isnan(max_distance) || (max_distance < 0.0f)) {
        return {};
    }
    const glm::dvec3 direction_d{direction};
    const double     length = glm::length(direction_d);
    if (!(length > 0.0)) {
        return {};
    }
    const Ray ray{.origin = glm::dvec3{origin}, .direction = direction_d / length};

    // Each region walks only its own span of the ray, so a sparse terrain costs its allocated regions, never the gaps.
    Cell_hit hit{};
    for (const Region_map::value_type& entry : terrain.get_regions()) {
        const double t_limit = std::min(static_cast<double>(max_distance), hit.t);
        walk_region(terrain, entry.first, *entry.second, ray, t_limit, hit);
    }
    if (hit.t == c_no_time) {
        return {};
    }
    const glm::dvec3 position = ray.origin + (ray.direction * hit.t);
    return Ray_hit{
        .distance = static_cast<float>(hit.t),
        .position = glm::vec3{position},
        .normal   = glm::vec3{hit.normal},
        .face     = (glm::dot(ray.direction, hit.normal) < 0.0) ? Ray_face::front : Ray_face::back
    };
}

}
