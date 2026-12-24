#include "level/kit_grid_solid.hpp"
#include "level/kit_blocks.hpp"
#include "level/kit_mesh_builder.hpp"
#include "level/kit_part_blocks.hpp"
#include "level/kit_shape_checks.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <array>
#include <cmath>

namespace editor {

namespace {

// Triangles from one vertex to a polyline, wound (corner, rim[i + 1], rim[i]): a strip whose first row repeats the corner.
void add_fan_strip(Kit_mesh_builder& builder, const uint32_t corner, const std::span<const uint32_t> rim)
{
    const std::vector<uint32_t> apex(rim.size(), corner);
    builder.add_strip(apex, rim);
}

// The numbers of the vertices of a grid whose first one is `first`.
class Grid
{
public:
    [[nodiscard]] auto at(const std::size_t row, const std::size_t point) const -> uint32_t
    {
        return first + static_cast<uint32_t>((row * row_points) + point);
    }

    uint32_t    first     {0};
    std::size_t rows      {0};
    std::size_t row_points{0};
};

void add_hard_border(Kit_mesh_builder& builder, const Grid& grid, const std::span<const std::size_t> rows, const std::span<const std::size_t> points)
{
    for (std::size_t j = 0; (j + 1) < grid.rows; ++j) {
        for (const std::size_t point : points) {
            builder.add_hard_edge(grid.at(j, point), grid.at(j + 1, point));
        }
    }
    for (std::size_t i = 0; (i + 1) < grid.row_points; ++i) {
        for (const std::size_t row : rows) {
            builder.add_hard_edge(grid.at(row, i), grid.at(row, i + 1));
        }
    }
}

void add_wall(Kit_mesh_builder& builder, const Kit_frame& frame, const Kit_grid_solid& solid, const std::span<const glm::vec3> points, const std::size_t row_count)
{
    // One surface patch, u along the rows and v down the columns, each column as wide as its widest cell and each row
    // band as long as its longest.
    std::vector<float> point_s;
    std::vector<float> ring_t;
    const float around_length = get_kit_widest_cell_s(points, solid.row_points, Kit_loft_wrap::open, point_s);
    get_kit_longest_cell_t(points, solid.row_points, ring_t);
    const uint32_t first = add_loft(builder, Kit_loft{
        .points        = points,
        .point_count   = solid.row_points,
        .wrap          = Kit_loft_wrap::open,
        .first_end     = Kit_loft_end::open,
        .last_end      = Kit_loft_end::open,
        .cell          = Kit_loft_cell::alternating,
        .around_length = around_length,
        .point_s       = point_s,
        .ring_t        = ring_t
    });
    const std::size_t n    = static_cast<std::size_t>(solid.row_points);
    const std::size_t top  = row_count - 1;
    const Grid        grid{.first = first, .rows = row_count, .row_points = n};
    // The rim of the level top is sharp by its angle.
    add_hard_border(builder, grid, std::array<std::size_t, 1>{0}, std::array<std::size_t, 2>{0, n - 1});
    std::vector<uint32_t> front_bottom(n);
    std::vector<uint32_t> front_top   (n);
    std::vector<uint32_t> back_bottom (n);
    std::vector<uint32_t> back_top    (n);
    for (std::size_t i = 0; i < n; ++i) {
        const glm::vec3& low  = solid.points[i];
        const glm::vec3& high = solid.points[(top * n) + i];
        front_bottom[i] = grid.at(0, i);
        front_top   [i] = grid.at(top, i);
        back_bottom [i] = builder.add_vertex(frame.at(glm::vec3{low.x,  low.y,  solid.end}));
        back_top    [i] = builder.add_vertex(frame.at(glm::vec3{high.x, high.y, solid.end}));
    }

    const uint32_t skirt_facet = builder.get_facet_count();
    builder.add_strip(back_top, back_bottom);
    builder.add_strip(back_bottom, front_bottom);
    // The ends: fans from the back bottom corner, which sees the whole end outline.
    std::vector<uint32_t> rim;
    rim.push_back(back_top.front());
    for (std::size_t j = row_count; j-- > 0; ) {
        rim.push_back(grid.at(j, 0));
    }
    add_fan_strip(builder, back_bottom.front(), rim);
    rim.clear();
    for (std::size_t j = 0; j < row_count; ++j) {
        rim.push_back(grid.at(j, n - 1));
    }
    rim.push_back(back_top.back());
    add_fan_strip(builder, back_bottom.back(), rim);
    const uint32_t slot = builder.get_slot();
    builder.set_slot(solid.top_slot);
    builder.add_strip(front_top, back_top);
    builder.set_slot(slot);
    builder.map_planar(skirt_facet, get_kit_flat_frame(frame));
}

void add_ground(Kit_mesh_builder& builder, const Kit_frame& frame, const Kit_grid_solid& solid, const std::span<const glm::vec3> points, const std::size_t row_count)
{
    // One surface patch projected from above, as every level face maps (u east, v south), so it continues a floor beside it.
    const uint32_t top_facet = builder.get_facet_count();
    const uint32_t first     = add_loft(builder, Kit_loft{
        .points      = points,
        .point_count = solid.row_points,
        .wrap        = Kit_loft_wrap::open,
        .first_end   = Kit_loft_end::open,
        .last_end    = Kit_loft_end::open,
        .cell        = Kit_loft_cell::alternating
    });
    builder.map_projected(top_facet, Kit_texture_frame{.origin = frame.origin, .x_axis = frame.x, .up_axis = -frame.z});
    const std::size_t n    = static_cast<std::size_t>(solid.row_points);
    const std::size_t last = row_count - 1;
    const Grid        grid{.first = first, .rows = row_count, .row_points = n};
    add_hard_border(builder, grid, std::array<std::size_t, 2>{0, last}, std::array<std::size_t, 2>{0, n - 1});
    const auto add_corner = [&](const std::size_t row, const std::size_t point) {
        const glm::vec3& p = solid.points[(row * n) + point];
        return builder.add_vertex(frame.at(glm::vec3{p.x, solid.end, p.z}));
    };
    const uint32_t back_left   = add_corner(0, 0);
    const uint32_t back_right  = add_corner(last, 0);
    const uint32_t front_left  = add_corner(0, n - 1);
    const uint32_t front_right = add_corner(last, n - 1);

    // The underside, then back, front and ends as fans from the corner that sees the outline.
    const uint32_t skirt_facet = builder.get_facet_count();
    const std::array<uint32_t, 2> bottom_first{back_left,  back_right};
    const std::array<uint32_t, 2> bottom_second{front_left, front_right};
    builder.add_strip(bottom_first, bottom_second);
    std::vector<uint32_t> rim;
    rim.push_back(back_right);
    for (std::size_t j = row_count; j-- > 0; ) {
        rim.push_back(grid.at(j, 0));
    }
    add_fan_strip(builder, back_left, rim);
    rim.clear();
    for (std::size_t j = 0; j < row_count; ++j) {
        rim.push_back(grid.at(j, n - 1));
    }
    rim.push_back(front_right);
    add_fan_strip(builder, front_left, rim);
    rim.clear();
    for (std::size_t i = 0; i < n; ++i) {
        rim.push_back(grid.at(0, i));
    }
    rim.push_back(front_left);
    add_fan_strip(builder, back_left, rim);
    rim.clear();
    rim.push_back(front_right);
    for (std::size_t i = n; i-- > 0; ) {
        rim.push_back(grid.at(last, i));
    }
    add_fan_strip(builder, back_right, rim);
    builder.map_planar(skirt_facet, get_kit_flat_frame(frame));
}

// Whether the triangles from the origin to an outline all turn one way.
[[nodiscard]] auto sees_outline(const std::span<const glm::vec2> outline) -> bool
{
    for (std::size_t k = 0; (k + 1) < outline.size(); ++k) {
        if (!(((outline[k].x * outline[k + 1].y) - (outline[k].y * outline[k + 1].x)) > 0.0f)) {
            return false;
        }
    }
    return true;
}

} // anonymous namespace

auto c_str(const Kit_grid_side side) -> const char*
{
    return (side == Kit_grid_side::wall) ? "wall" : "ground";
}

auto check_kit_grid_solid(const Kit_grid_solid& solid) -> std::string
{
    const std::size_t count = solid.points.size();
    const std::size_t n     = static_cast<std::size_t>(std::max(solid.row_points, 1));
    if ((solid.row_points < 2) || ((count % n) != 0) || ((count / n) < 2)) {
        return fmt::format("{} points make no grid with {} in a row; it takes 2 rows or more of 2 points or more", count, solid.row_points);
    }
    const std::size_t rows    = count / n;
    const bool        is_wall = solid.side == Kit_grid_side::wall;
    const float       reach   = std::max(get_kit_reach(solid.points), std::abs(solid.end));
    if (std::string refusal = check_kit_reach(reach); !refusal.empty()) {
        return refusal;
    }
    // Neighbours stay apart, as those of a loft do.
    const float least = c_kit_near_miss_distance * std::max(1.0f, reach);
    // Along a row, from row to row and away from the end the grid only goes forward.
    for (std::size_t k = 0; k < count; ++k) {
        const glm::vec3&  p      = solid.points[k];
        const std::size_t row    = k / n;
        const std::size_t place  = k % n;
        const glm::vec3   along  = ((place + 1) < n)    ? (solid.points[k + 1] - p) : glm::vec3{1.0f};
        const glm::vec3   across = ((row   + 1) < rows) ? (solid.points[k + n] - p) : glm::vec3{1.0f};
        if (is_wall ? (!(along.x > least) || !(across.y > least)) : (!(along.z > least) || !(across.x > least))) {
            return fmt::format("The grid turns back at the point {} of the row {}", place + 1, row + 1);
        }
        if (is_wall ? !(p.z > solid.end) : !(p.y > solid.end)) {
            return fmt::format("The point {} of the row {} is at {}, past the end of the solid at {}", place + 1, row + 1, is_wall ? p.z : p.y, solid.end);
        }
        // Seen from above the triangles of a cell of the ground run one way, however it is split.
        if (!is_wall && ((place + 1) < n) && ((row + 1) < rows)) {
            const std::array<glm::vec3, 4> cell{p, solid.points[k + 1], solid.points[k + n + 1], solid.points[k + n]};
            for (std::size_t c = 0; c < cell.size(); ++c) {
                const glm::vec3 a = cell[(c + 1) % 4] - cell[c];
                const glm::vec3 b = cell[(c + 3) % 4] - cell[c];
                if (!(((a.z * b.x) - (a.x * b.z)) > 0.0f)) {
                    return fmt::format("The grid folds over at the point {} of the row {}", place + 1, row + 1);
                }
            }
        }
        const float level = is_wall ? p.y : 0.0f;
        if (is_wall && ((row == 0) || ((row + 1) == rows)) && (level != solid.points[row * n].y)) {
            return fmt::format("The {} row of a wall is not level", (row == 0) ? "first" : "last");
        }
    }
    // Each flat side is a fan from a corner at the end of the solid: (away from the end or along the side, the other).
    std::vector<glm::vec2> outline;
    const auto sees_side = [&](const std::size_t first, const std::size_t step, const std::size_t size, const auto& get_point) {
        outline.clear();
        for (std::size_t k = 0; k < size; ++k) {
            outline.push_back(get_point(solid.points[first + (k * step)] - solid.points[first], solid.points[first + (k * step)]));
        }
        return sees_outline(outline);
    };
    const auto wall_end    = [&solid](const glm::vec3& from_first, const glm::vec3& p) { return glm::vec2{p.z - solid.end, from_first.y}; };
    const auto ground_end  = [&solid](const glm::vec3& from_first, const glm::vec3& p) { return glm::vec2{p.y - solid.end, from_first.z}; };
    const auto ground_side = [&solid](const glm::vec3& from_first, const glm::vec3& p) { return glm::vec2{p.y - solid.end, from_first.x}; };
    const bool is_seen = is_wall
        ? (sees_side(0, n, rows, wall_end) && sees_side(n - 1, n, rows, wall_end))
        : (sees_side(0, 1, n, ground_end) && sees_side((rows - 1) * n, 1, n, ground_end) && sees_side(0, n, rows, ground_side) && sees_side(n - 1, n, rows, ground_side));
    if (!is_seen) {
        return "A border of the grid hides a part of itself from the corner its flat side is a fan about";
    }
    return {};
}

void add_kit_grid_solid(Kit_mesh_builder& builder, const Kit_frame& frame, const Kit_grid_solid& solid)
{
    // Made about the origin of the frame: far from it points of the grid would be one.
    const Kit_frame turn{.origin = glm::vec3{0.0f}, .x = frame.x, .y = frame.y, .z = frame.z};
    const uint32_t  first = static_cast<uint32_t>(builder.get_positions().size());
    std::vector<glm::vec3> points;
    points.reserve(solid.points.size());
    for (const glm::vec3& point : solid.points) {
        points.push_back(turn.at(point));
    }
    const std::size_t row_count = points.size() / static_cast<std::size_t>(solid.row_points);
    if (solid.side == Kit_grid_side::wall) {
        add_wall(builder, turn, solid, points, row_count);
    } else {
        add_ground(builder, turn, solid, points, row_count);
    }
    builder.place_from(first, Kit_frame{.origin = frame.origin}, Kit_branch_w1::from_scope);
}

Kit_grid_solid_part::Kit_grid_solid_part(const std::shared_ptr<const std::vector<glm::vec3>>& points, const Kit_grid_solid& solid)
    : m_points{points}
    , m_solid {solid}
{
    m_solid.points = {};
}

void Kit_grid_solid_part::add_to(Kit_mesh_builder& builder, const Kit_frame& frame, const Kit_part_placement&) const
{
    Kit_grid_solid solid = m_solid;
    solid.points = *m_points;
    add_kit_grid_solid(builder, frame, solid);
}

auto Kit_grid_solid_part::get_slot_count() const -> std::size_t
{
    return (m_solid.side == Kit_grid_side::wall) ? (static_cast<std::size_t>(m_solid.top_slot) + 1) : 0;
}

} // namespace editor
