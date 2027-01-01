#include "level/kit_region_section.hpp"
#include "level/kit_shape_checks.hpp"

#include "erhe_geometry/region_2d.hpp"
#include "erhe_geometry/region_triangulate.hpp"
#include "erhe_verify/verify.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace editor {

using erhe::geometry::Region_2d;
using erhe::geometry::Region_loop;
using erhe::geometry::Region_loop_kind;
using erhe::geometry::Region_status;

auto Kit_region_section::get_edge_kind(const std::size_t i) const -> Region_loop_kind
{
    const std::span<const Region_loop> region_loops = region->get_loops();
    const auto after = std::ranges::upper_bound(region_loops, edges[i], {}, &Region_loop::first_point);
    return std::prev(after)->kind;
}

auto get_kit_region_reach(const Region_2d& region) -> float
{
    glm::dvec2 low {0.0};
    glm::dvec2 high{0.0};
    static_cast<void>(erhe::geometry::region_bounds(region, low, high));
    return static_cast<float>(std::max({std::abs(low.x), std::abs(low.y), std::abs(high.x), std::abs(high.y)}));
}

auto get_kit_least_corner_height(const float reach) -> float
{
    return 4.0f * std::numeric_limits<float>::epsilon() * reach; // the rounding of three points and a turn of the frame
}

auto make_kit_region_section(
    const std::shared_ptr<const Region_2d>& region,
    const Kit_region_turn                   turn,
    const float                             least_corner_height,
    Kit_region_section&                     out_section
) -> Region_status
{
    erhe::geometry::Region_pieces pieces;
    const Region_status           status = erhe::geometry::region_convex_pieces(*region, pieces, static_cast<double>(least_corner_height) * erhe::geometry::region_units_per_meter);
    if (status != Region_status::ok) {
        return status;
    }
    Kit_region_section    section;
    std::vector<uint32_t> section_points(region->get_points().size()); // by the points of the region
    section.region = region;
    section.turn   = turn;
    for (const std::vector<uint32_t>& outline : pieces.outlines) {
        const uint32_t count = static_cast<uint32_t>(outline.size());
        const uint32_t first = static_cast<uint32_t>(section.points.size());
        for (uint32_t i = 0; i < count; ++i) {
            const bool     is_as_region = turn == Kit_region_turn::as_region;
            const uint32_t point        = outline[is_as_region ? i : ((count - i) % count)];
            section_points[point] = first + i;
            section.region_points.push_back(point);
            section.edges        .push_back(outline[is_as_region ? i : (count - 1 - i)]);
            section.points       .emplace_back(erhe::geometry::region_to_meters(region->get_points()[point]));
        }
        section.loops.push_back(Kit_region_section::Loop{.first = first, .count = count});
    }
    section.pieces = std::move(pieces.pieces);
    map_kit_section_pieces(section.pieces, section_points, turn);
    out_section = std::move(section);
    return Region_status::ok;
}

void map_kit_section_pieces(std::vector<std::vector<uint32_t>>& io_pieces, const std::span<const uint32_t> section_points, const Kit_region_turn turn)
{
    for (std::vector<uint32_t>& piece : io_pieces) {
        for (uint32_t& point : piece) {
            point = section_points[point];
        }
        if (turn == Kit_region_turn::reversed) {
            std::ranges::reverse(piece);
        }
        std::ranges::rotate(piece, std::ranges::min_element(piece));
    }
}

auto check_kit_section_points(const Kit_region_section& section, const std::span<const glm::vec2> points, const float reach) -> std::string
{
    const float least = c_kit_near_miss_distance * std::max(1.0f, reach);
    for (const Kit_region_section::Loop& loop : section.loops) {
        for (uint32_t i = 0; i < loop.count; ++i) {
            const glm::vec2& a = points[loop.first + i];
            const glm::vec2& b = points[loop.first + ((i + 1) % loop.count)];
            if (glm::distance(a, b) <= least) {
                return fmt::format("The outline has two points within {:.2g} m at ({:.4g}, {:.4g}), which are one for a solid of this size: Region Simplify drops such points", least, a.x, a.y);
            }
        }
    }
    return {};
}

auto check_kit_section_pieces(
    const std::span<const std::vector<uint32_t>> pieces,
    const std::span<const glm::vec2>             points,
    const std::span<const glm::vec3>             positions,
    const glm::vec3&                             normal,
    const float                                  reach
) -> std::string
{
    constexpr double least_sine = 1.0e-6; // as check_kit_mesh() has it
    const double     least      = static_cast<double>(get_kit_least_corner_height(reach));
    for (const std::vector<uint32_t>& piece : pieces) {
        const std::size_t count  = piece.size();
        const auto        at     = [&piece, &positions, count](const std::size_t i) -> glm::dvec3 { return glm::dvec3{positions[piece[i % count]]}; };
        const glm::dvec3  origin = at(0);
        const auto        get_farthest = [&at, count](const glm::dvec3& from) -> std::size_t {
            std::size_t farthest = 0;
            for (std::size_t i = 1; i < count; ++i) {
                farthest = (glm::distance(from, at(i)) > glm::distance(from, at(farthest))) ? i : farthest;
            }
            return farthest;
        };
        glm::dvec3 area{0.0}; // doubled
        for (std::size_t i = 1; (i + 1) < count; ++i) {
            area += glm::cross(at(i) - origin, at(i + 1) - origin);
        }
        const glm::dvec3 end    = at(get_farthest(origin));
        const double     length = glm::distance(end, at(get_farthest(end)));
        const double     width  = (length > 0.0) ? (std::max(0.0, glm::dot(area, glm::normalize(glm::dvec3{normal}))) / length) : 0.0;
        if (!(width > least)) {
            glm::vec2 middle{0.0f};
            for (const uint32_t point : piece) {
                middle += points[point] / static_cast<float>(count);
            }
            return fmt::format(
                "The region is about {:.2g} m thin at ({:.6g}, {:.6g}), which is nothing for a solid that reaches {:.4g} m: it is thicker there, or nearer to the origin",
                width, middle.x, middle.y, reach
            );
        }
        const glm::dvec3 up = glm::normalize(area);
        for (std::size_t i = 0; i < count; ++i) {
            const glm::dvec3 a = at(i + 1) - at(i);
            const glm::dvec3 b = at(i + 2) - at(i + 1);
            if (!(glm::dot(glm::cross(a, b), up) > (least_sine * glm::length(a) * glm::length(b)))) {
                const glm::vec2& corner = points[piece[(i + 1) % count]];
                return fmt::format("The region has a corner at ({:.6g}, {:.6g}) that is none for a solid that reaches {:.4g} m: Region Simplify drops such points", corner.x, corner.y, reach);
            }
        }
    }
    return {};
}

auto check_kit_section_pieces(const std::span<const std::vector<uint32_t>> pieces, const std::span<const glm::vec2> points, const Kit_region_turn turn, const float reach) -> std::string
{
    std::vector<glm::vec3> positions;
    positions.reserve(points.size());
    for (const glm::vec2& point : points) {
        positions.emplace_back(point, 0.0f);
    }
    return check_kit_section_pieces(pieces, points, positions, glm::vec3{0.0f, 0.0f, (turn == Kit_region_turn::as_region) ? 1.0f : -1.0f}, reach);
}

void tag_kit_region_facets(Kit_mesh_builder& builder, const Kit_region_section& section, const std::size_t i, const uint32_t first_facet, const uint32_t end_facet)
{
    builder.add_facet_tag(first_facet, end_facet, (section.get_edge_kind(i) == Region_loop_kind::hole) ? erhe::geometry::c_tag_hole : erhe::geometry::c_tag_side);
    if (const std::string_view name = section.region->get_edge_name(section.edges[i]); !name.empty()) {
        builder.add_facet_tag(first_facet, end_facet, name);
    }
}

void tag_kit_region_sides(Kit_mesh_builder& builder, const Kit_region_section& section, const Kit_region_section::Loop& loop, const uint32_t band_count, const uint32_t first_facet)
{
    const uint32_t cell_count  = band_count * loop.count;
    const uint32_t facet_count = builder.get_facet_count() - first_facet;
    ERHE_VERIFY((cell_count > 0) && ((facet_count % cell_count) == 0));
    const uint32_t facets_per_cell = facet_count / cell_count; // a quad, or its two triangles
    for (uint32_t cell = 0; cell < cell_count; ++cell) {
        const uint32_t facet = first_facet + (cell * facets_per_cell);
        tag_kit_region_facets(builder, section, loop.first + (cell % loop.count), facet, facet + facets_per_cell);
    }
}

void add_kit_region_ends(Kit_mesh_builder& builder, const Kit_region_section& section, const Kit_region_ends& ends)
{
    ERHE_VERIFY((ends.loop_vertices.size() == section.loops.size()) && (ends.ring_count >= 2));
    std::vector<uint32_t> first_vertex(section.points.size()); // of each point, in the first ring
    std::vector<uint32_t> last_vertex (section.points.size());
    for (std::size_t l = 0; l < section.loops.size(); ++l) {
        const Kit_region_section::Loop& loop = section.loops[l];
        for (uint32_t i = 0; i < loop.count; ++i) {
            first_vertex[loop.first + i] = ends.loop_vertices[l] + i;
            last_vertex [loop.first + i] = ends.loop_vertices[l] + ((ends.ring_count - 1) * loop.count) + i;
        }
    }

    const uint32_t        saved_slot = builder.get_slot();
    std::vector<uint32_t> corners;
    {
        const Kit_texture_scope scope{builder, 0.0f, Kit_texture_kind::metric}; // map_planar() gives the coordinates
        for (const Kit_region_ends::End* const end : {&ends.first, &ends.last}) {
            const uint32_t first_facet = builder.get_facet_count();
            builder.set_slot(end->slot);
            for (const std::vector<uint32_t>& piece : end->pieces) {
                corners.clear();
                for (std::size_t k = 0; k < piece.size(); ++k) {
                    corners.push_back((end == &ends.first) ? first_vertex[piece[piece.size() - 1 - k]] : last_vertex[piece[k]]);
                }
                builder.add_polygon(corners);
            }
            if (!end->pieces.empty()) {
                builder.map_planar(first_facet, ends.flat_frame);
                builder.add_facet_tag(first_facet, builder.get_facet_count(), erhe::geometry::c_tag_cap);
                for (const char* const tag : end->tags) {
                    if (tag != nullptr) {
                        builder.add_facet_tag(first_facet, builder.get_facet_count(), tag);
                    }
                }
            }
        }
        builder.set_slot(saved_slot);
    }

    bool any_hard = false;
    for (std::size_t l = 0; l < section.loops.size(); ++l) {
        const uint32_t count = section.loops[l].count;
        for (const Kit_region_ends::End* const end : {&ends.first, &ends.last}) {
            const uint32_t ring = ends.loop_vertices[l] + ((end == &ends.first) ? 0 : ((ends.ring_count - 1) * count));
            if (!end->pieces.empty() && ((ends.shading == Kit_loft_shading::smooth) || builder.has_smooth_edge(ring, count, Kit_strip_path::closed, ends.first_facet))) {
                builder.add_hard_loop(ring, count);
                any_hard = true;
            }
        }
    }
    if (any_hard && (ends.shading == Kit_loft_shading::by_angle)) {
        builder.add_hard_edges_by_angle(ends.first_facet, builder.get_crease_degrees());
    }
}

} // namespace editor
