#include "level/kit_region_blocks.hpp"
#include "level/kit_shape_checks.hpp"

#include "erhe_geometry/region_2d.hpp"
#include "erhe_geometry/region_triangulate.hpp"

#include "erhe_verify/verify.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <span>
#include <utility>

namespace editor {

using erhe::geometry::Region_2d;
using erhe::geometry::Region_loop;
using erhe::geometry::Region_loop_kind;
using erhe::geometry::Region_status;

namespace {

// A longer miter of a hole's or an inner corner is cut by the offset, and the edges of the ends no longer pair.
constexpr double c_taper_miter_limit = 10.0;

[[nodiscard]] auto resolve_slot(const int slot, const uint32_t part_slot) -> uint32_t
{
    return (slot == c_kit_part_own_slot) ? part_slot : static_cast<uint32_t>(slot);
}

// The narrow end of an extrusion: the section with each edge moved in.
class Narrow_end
{
public:
    std::string                       refusal; // empty: it is made
    Kit_region_extrusion_part::Narrow shape;
};

[[nodiscard]] auto make_narrow_end(const Kit_region_section& section, const Kit_region_turn turn, const float reach, const double amount) -> Narrow_end
{
    Region_2d            region;
    std::vector<int32_t> source_edges;
    if (
        const Region_status status = erhe::geometry::region_offset(*section.region, {.delta = -amount, .miter_limit = c_taper_miter_limit}, region, &source_edges);
        status != Region_status::ok
    ) {
        return {.refusal = fmt::format("The taper cannot be made: {}", erhe::geometry::c_str(status))};
    }
    const Narrow_end unpaired{.refusal = fmt::format("The taper of {:.4g} m joins, cuts or removes edges of the region, and both ends need the same ones", amount)};
    const uint32_t   count = static_cast<uint32_t>(section.points.size());
    if (source_edges.size() != count) {
        return unpaired;
    }
    constexpr uint32_t    c_none = UINT32_MAX;
    std::vector<uint32_t> narrow_points(count, c_none); // by the points of the source, whose edges start at the point of their number
    for (uint32_t i = 0; i < count; ++i) {
        const int32_t source_edge = source_edges[i];
        if ((source_edge == erhe::geometry::region_no_source) || (narrow_points[static_cast<std::size_t>(source_edge)] != c_none)) {
            return unpaired;
        }
        narrow_points[static_cast<std::size_t>(source_edge)] = i;
    }
    std::vector<uint32_t> next_narrow(count); // by the points of the narrow region
    for (const Region_loop& loop : region.get_loops()) {
        for (uint32_t i = 0; i < loop.point_count; ++i) {
            next_narrow[loop.first_point + i] = loop.first_point + ((i + 1) % loop.point_count);
        }
    }
    Narrow_end            narrow;
    std::vector<uint32_t> section_points(count); // by the points of the narrow region
    narrow.shape.points.resize(count);
    for (const Kit_region_section::Loop& loop : section.loops) {
        for (uint32_t i = 0; i < loop.count; ++i) {
            const uint32_t at   = loop.first + i;
            const uint32_t next = loop.first + ((i + 1) % loop.count);
            const uint32_t a    = narrow_points[section.region_points[at]];
            const uint32_t b    = narrow_points[section.region_points[next]];
            if ((next_narrow[a] != b) && (next_narrow[b] != a)) { // a reversed section goes the other way
                return unpaired;
            }
            narrow.shape.points[at] = glm::vec2{erhe::geometry::region_to_meters(region.get_points()[a])};
            section_points[a]       = at;
        }
    }
    if (!check_kit_section_points(section, narrow.shape.points, reach).empty()) {
        return unpaired;
    }
    erhe::geometry::Region_pieces pieces;
    const double                  least_height = static_cast<double>(get_kit_least_corner_height(reach)) * erhe::geometry::region_units_per_meter;
    if (const Region_status status = erhe::geometry::region_convex_pieces(region, pieces, least_height); status != Region_status::ok) {
        return {.refusal = erhe::geometry::c_str(status)};
    }
    narrow.shape.pieces = std::move(pieces.pieces);
    map_kit_section_pieces(narrow.shape.pieces, section_points, turn);
    if (const std::string refusal = check_kit_section_pieces(narrow.shape.pieces, narrow.shape.points, turn, reach); !refusal.empty()) {
        return {.refusal = fmt::format("At the narrow end of the taper of {:.4g} m: {}", amount, refusal)};
    }
    return narrow;
}

// A taper below the amount, of three digits, that was tried and works; 0: none was found.
[[nodiscard]] auto find_working_taper(const Kit_region_section& section, const Kit_region_turn turn, const float reach, const double amount) -> double
{
    double works = 0.0;
    double fails = amount;
    for (int i = 0; i < 12; ++i) {
        const double middle = 0.5 * (works + fails);
        (make_narrow_end(section, turn, reach, middle).refusal.empty() ? works : fails) = middle;
    }
    if (works == 0.0) {
        return 0.0;
    }
    const double digit   = std::pow(10.0, std::floor(std::log10(works)) - 2.0);
    const double rounded = std::floor(works / digit) * digit;
    return make_narrow_end(section, turn, reach, rounded).refusal.empty() ? rounded : 0.0;
}

[[nodiscard]] auto make_narrow(const Kit_region_section& section, const Kit_region_turn turn, const float reach, const double amount, Kit_region_extrusion_part::Narrow& out_narrow) -> std::string
{
    Narrow_end narrow = make_narrow_end(section, turn, reach, amount);
    if (narrow.refusal.empty()) {
        out_narrow = std::move(narrow.shape);
        return {};
    }
    const double working = find_working_taper(section, turn, reach, amount);
    return (working > 0.0) ? fmt::format("{}; {:.3g} m works", narrow.refusal, working) : narrow.refusal;
}

} // anonymous namespace

Kit_region_extrusion_part::Kit_region_extrusion_part(Kit_region_section&& section, Narrow&& narrow, const Kit_region_extrusion_shape& shape)
    : m_section{std::move(section)}
    , m_narrow {std::move(narrow)}
    , m_shape  {shape}
{
}

void Kit_region_extrusion_part::add_to(Kit_mesh_builder& builder, const Kit_frame& frame, const Kit_part_placement& placement) const
{
    const bool                                has_taper      = !m_narrow.points.empty();
    const bool                                is_front_wide  = !has_taper || (m_shape.taper < 0.0f);
    const std::vector<glm::vec2>&             front_points   = is_front_wide ? m_section.points : m_narrow.points;
    const std::vector<glm::vec2>&             back_points    = (is_front_wide && has_taper) ? m_narrow.points : m_section.points;
    const std::vector<std::vector<uint32_t>>& front_pieces   = is_front_wide ? m_section.pieces : m_narrow.pieces;
    const std::vector<std::vector<uint32_t>>& back_pieces    = (is_front_wide && has_taper) ? m_narrow.pieces : m_section.pieces;
    const uint32_t                            slot           = builder.get_slot();
    const uint32_t                            hole_slot      = resolve_slot(m_shape.hole_slot, slot);
    const uint32_t                            first_facet    = builder.get_facet_count();

    std::vector<uint32_t>  loop_vertices;
    std::vector<glm::vec3> points;
    std::vector<float>     point_s;
    std::vector<uint32_t>  slots; // by the edges
    for (const Kit_region_section::Loop& loop : m_section.loops) {
        points.clear();
        for (const auto& [ring, along] : {std::pair{&back_points, m_shape.back}, std::pair{&front_points, m_shape.front}}) {
            for (uint32_t i = 0; i < loop.count; ++i) {
                points.push_back(frame.at(get_kit_extrusion_point(m_shape.axis, (*ring)[loop.first + i], along)));
            }
        }
        // As add_extrusion() measures its outline, here the wide end.
        const std::span<const glm::vec3> wide   = std::span<const glm::vec3>{points}.subspan(is_front_wide ? loop.count : 0, loop.count);
        float                            length = 0.0f;
        point_s.clear();
        for (uint32_t i = 0; i < loop.count; ++i) {
            point_s.push_back(length);
            length += glm::length(wide[(i + 1) % loop.count] - wide[i]);
        }
        for (float& s : point_s) {
            s /= std::max(length, 1.0e-6f);
        }
        slots.clear();
        for (uint32_t i = 0; i < loop.count; ++i) {
            slots.push_back((m_section.get_edge_kind(loop.first + i) == Region_loop_kind::hole) ? hole_slot : slot);
        }
        const uint32_t loop_first_facet = builder.get_facet_count();
        loop_vertices.push_back(
            add_loft(
                builder,
                Kit_loft{
                    .points        = points,
                    .point_count   = static_cast<int>(loop.count),
                    .first_end     = Kit_loft_end::open,
                    .last_end      = Kit_loft_end::open,
                    .cell_slots    = slots,
                    .map           = (m_shape.map == Kit_extrusion_map::along) ? Kit_loft_map::along : Kit_loft_map::around,
                    .around_length = length,
                    .point_s       = point_s
                }
            )
        );
        tag_kit_region_sides(builder, m_section, loop, 1, loop_first_facet);
    }
    // Front and back are the words of the node; an upright solid has a top and a bottom too.
    const bool        is_upright  = (m_shape.axis == Kit_axis::y);
    const bool        is_front_up = (m_shape.front > m_shape.back);
    const char* const front_tag   = is_upright ? (is_front_up ? "top" : "bottom") : nullptr;
    const char* const back_tag    = is_upright ? (is_front_up ? "bottom" : "top") : nullptr;

    Kit_region_ends ends{
        .loop_vertices = loop_vertices,
        .ring_count    = 2,
        .first_facet   = first_facet,
        .first         = {.slot = resolve_slot(m_shape.back_slot,  slot), .tags = {"back", back_tag}},
        .last          = {.slot = resolve_slot(m_shape.front_slot, slot), .tags = {"front", front_tag}},
        .flat_frame    = (m_shape.map_space == Kit_map_space::part) ? placement.place(Kit_texture_frame{}) : Kit_texture_frame{}
    };
    if (m_shape.back_end == Kit_region_end::closed) {
        ends.first.pieces = back_pieces;
    }
    if (m_shape.front_end == Kit_region_end::closed) {
        ends.last.pieces = front_pieces;
    }
    add_kit_region_ends(builder, m_section, ends);
}

auto Kit_region_extrusion_part::get_slot_count() const -> std::size_t
{
    return static_cast<std::size_t>(std::max({m_shape.front_slot, m_shape.back_slot, m_shape.hole_slot}) + 1);
}

auto make_kit_region_extrusion(
    const std::shared_ptr<const Region_2d>&           region,
    const Kit_region_extrusion_shape&                 shape,
    std::shared_ptr<const Kit_region_extrusion_part>& out_part
) -> std::string
{
    if (region->is_empty()) {
        return "The region is empty";
    }
    if (!std::isfinite(shape.front) || !std::isfinite(shape.back) || (shape.front == shape.back)) {
        return "The extrusion has no depth";
    }
    if (!std::isfinite(shape.taper)) {
        return "The taper is not finite";
    }
    // (z, y) and (x, z) are left-handed seen from the end of their axis.
    const bool            is_forward = (shape.front > shape.back) == (shape.axis == Kit_axis::z);
    const Kit_region_turn turn       = is_forward ? Kit_region_turn::as_region : Kit_region_turn::reversed;
    const float           reach      = std::max({get_kit_region_reach(*region), std::abs(shape.front), std::abs(shape.back)});
    Kit_region_section    section;
    if (const Region_status status = make_kit_region_section(region, turn, get_kit_least_corner_height(reach), section); status != Region_status::ok) {
        return erhe::geometry::c_str(status);
    }
    if (std::string refusal = check_kit_piece_size("depth", std::abs(shape.front - shape.back), reach); !refusal.empty()) {
        return refusal;
    }
    if (std::string refusal = check_kit_section_points(section, section.points, reach); !refusal.empty()) {
        return refusal;
    }
    if (std::string refusal = check_kit_section_pieces(section.pieces, section.points, turn, reach); !refusal.empty()) {
        return refusal;
    }
    Kit_region_extrusion_part::Narrow narrow;
    if (shape.taper != 0.0f) {
        if (std::string refusal = make_narrow(section, turn, reach, std::abs(static_cast<double>(shape.taper)), narrow); !refusal.empty()) {
            return refusal;
        }
    }
    out_part = std::make_shared<const Kit_region_extrusion_part>(std::move(section), std::move(narrow), shape);
    return {};
}

Kit_region_lathe_part::Kit_region_lathe_part(Kit_region_section&& section, std::vector<Surface>&& surfaces)
    : m_section {std::move(section)}
    , m_surfaces{std::move(surfaces)}
{
}

void Kit_region_lathe_part::add_to(Kit_mesh_builder& builder, const Kit_frame& frame, const Kit_part_placement& placement) const
{
    for (const Surface& surface : m_surfaces) {
        const uint32_t first_facet = builder.get_facet_count();
        surface.part.add_to(builder, frame, placement);
        tag_surface(builder, surface, first_facet);
    }
}

// The facets run around for each edge between two rings, and then for the edges that the axis closes, the first and the last one.
void Kit_region_lathe_part::tag_surface(Kit_mesh_builder& builder, const Surface& surface, const uint32_t first_facet) const
{
    const Kit_region_section::Loop& loop  = m_section.loops[surface.loop];
    uint32_t                        facet = first_facet;
    const auto tag_edge = [&](const uint32_t edge, const uint32_t facet_count) {
        tag_kit_region_facets(builder, m_section, loop.first + ((surface.first_edge + edge) % loop.count), facet, facet + facet_count);
        facet += facet_count;
    };
    const Kit_lathe& lathe   = surface.part.get_lathe();
    const uint32_t   around  = surface.part.get_around_count();
    const bool       is_loop = (lathe.bottom == Kit_lathe_cap::loop);
    const uint32_t   last    = surface.edge_count - 1;
    for (uint32_t edge = is_loop ? 0 : 1; edge < (is_loop ? surface.edge_count : last); ++edge) {
        tag_edge(edge, around);
    }
    if (!is_loop) {
        tag_edge(0,    (lathe.bottom == Kit_lathe_cap::point) ? around : 1);
        tag_edge(last, (lathe.top == Kit_lathe_cap::point) ? around : 1);
    }
    ERHE_VERIFY(facet == builder.get_facet_count());
}

auto make_kit_region_lathe(
    const std::shared_ptr<const Region_2d>&       region,
    const std::shared_ptr<const Kit_profile>&     plan,
    const std::shared_ptr<const Kit_profile>&     scales,
    const Kit_lathe&                              lathe,
    std::shared_ptr<const Kit_region_lathe_part>& out_part
) -> std::string
{
    if (region->is_empty()) {
        return "The region is empty";
    }
    glm::dvec2 low{0.0};
    glm::dvec2 high{0.0};
    static_cast<void>(erhe::geometry::region_bounds(*region, low, high));
    if (low.x < 0.0) {
        return fmt::format("The region goes {:.4g} m beyond the axis, which is at x = 0: a Region Boolean can cut it there", -low.x);
    }
    const float        reach = get_kit_region_reach(*region);
    Kit_region_section section;
    if (const Region_status status = make_kit_region_section(region, Kit_region_turn::as_region, get_kit_least_corner_height(reach), section); status != Region_status::ok) {
        return erhe::geometry::c_str(status);
    }
    const float least = c_kit_near_miss_distance * std::max(1.0f, reach);

    std::vector<Kit_region_lathe_part::Surface> surfaces;
    const auto add_surface = [&](const std::shared_ptr<const Kit_profile>& profile, Kit_lathe&& ends, const std::size_t loop, const std::size_t first_edge, const std::size_t edge_count) -> std::string {
        const Kit_loft_wrap wrap = (ends.bottom == Kit_lathe_cap::loop) ? Kit_loft_wrap::closed : Kit_loft_wrap::open;
        if (const std::size_t i = find_doubled_kit_point(profile->points, wrap); i < profile->points.size()) {
            return fmt::format("The outline has two points at ({:.4g}, {:.4g}) that are one for a solid of this size: Region Simplify drops such points", profile->points[i].x, profile->points[i].y);
        }
        ends.segments = lathe.segments;
        ends.phase    = lathe.phase;
        surfaces.push_back(
            {.part = Kit_lathe_part{profile, plan, scales, ends}, .loop = loop, .first_edge = static_cast<uint32_t>(first_edge), .edge_count = static_cast<uint32_t>(edge_count)}
        );
        return {};
    };
    for (std::size_t l = 0; l < section.loops.size(); ++l) {
        const std::span<const glm::vec2> outline = section.get_loop_points(section.loops[l]);
        const std::size_t                count   = outline.size();
        const auto                       at      = [&outline, count](const std::size_t i) -> const glm::vec2& { return outline[i % count]; };
        std::size_t                      start   = count; // on the axis
        for (std::size_t i = 0; i < count; ++i) {
            if ((at(i).x > 0.0f) && (at(i).x <= least)) {
                return fmt::format("The region comes within {:.2g} m of the axis at y = {:.4g}: it lies on the axis, or farther from it", at(i).x, at(i).y);
            }
            if (at(i).x == 0.0f) {
                if ((at(i + 1).x != 0.0f) && (at((i + count) - 1).x != 0.0f)) {
                    return fmt::format("The region touches the axis in a point at y = {:.4g}, where the solid would have no thickness: it has an edge on the axis, or none of it is there", at(i).y);
                }
                start = std::min(start, i);
            }
        }
        if (start == count) {
            const std::shared_ptr<Kit_profile> profile = std::make_shared<Kit_profile>();
            profile->points.assign(outline.begin(), outline.end());
            if (std::string refusal = add_surface(profile, Kit_lathe{.bottom = Kit_lathe_cap::loop, .top = Kit_lathe_cap::loop}, l, 0, count); !refusal.empty()) {
                return refusal;
            }
            continue;
        }
        // Each way between two points on the axis; a flat end is a polygon.
        for (std::size_t i = start; i < (start + count); ++i) {
            if ((at(i).x != 0.0f) || (at(i + 1).x == 0.0f)) {
                continue;
            }
            const std::shared_ptr<Kit_profile> profile = std::make_shared<Kit_profile>();
            std::size_t                        end     = i + 1;
            for (; at(end).x != 0.0f; ++end) {
                profile->points.push_back(at(end));
            }
            const bool is_bottom_flat = profile->points.front().y == at(i).y;
            const bool is_top_flat    = profile->points.back ().y == at(end).y;
            Kit_lathe  ends{
                .bottom   = is_bottom_flat ? Kit_lathe_cap::polygon : Kit_lathe_cap::point,
                .top      = is_top_flat    ? Kit_lathe_cap::polygon : Kit_lathe_cap::point,
                .bottom_y = at(i).y,
                .top_y    = at(end).y
            };
            if (std::string refusal = add_surface(profile, std::move(ends), l, i % count, end - i); !refusal.empty()) {
                return refusal;
            }
        }
    }
    out_part = std::make_shared<const Kit_region_lathe_part>(std::move(section), std::move(surfaces));
    return {};
}

} // namespace editor
