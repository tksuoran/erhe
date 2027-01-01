#include "bevel_limit_tools.hpp"
#include "region_test_tools.hpp"

#include "erhe_geometry/facet_tags.hpp"
#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/mesh_report.hpp"
#include "erhe_geometry/operation/bevel_edges.hpp"
#include "erhe_geometry/region_triangulate.hpp"
#include "erhe_geometry/selection_rule.hpp"
#include "erhe_geometry/shapes/box.hpp"

#include <geogram/mesh/mesh.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <memory>
#include <numbers>
#include <random>
#include <set>
#include <string>
#include <utility>
#include <vector>

// Random plates whose ends are convex pieces: a soak of bevel_edges() at flat edges (doc/erhe/geometry.md "Flat faces").
namespace {

using namespace erhe::geometry;
using namespace region_test;
using erhe::geometry::operation::Bevel_between;
using erhe::geometry::operation::Bevel_edges_options;
using erhe::geometry::operation::Bevel_edges_result;

using Geometry_ptr = std::unique_ptr<Geometry>;

constexpr double c_epsilon = 2.0e-6; // some steps of float at 1 m

constexpr double c_texcoord_epsilon = 1.0e-4; // mean value weights in float, of a point close to an edge

constexpr double c_width_share = 0.05; // of the room of the outline: a piece with an almost straight corner folds above it

enum class End : unsigned int { bottom, top };

[[nodiscard]] auto get_position(const Geometry& geometry, const GEO::index_t vertex) -> glm::dvec3
{
    const GEO::vec3f p = get_pointf(geometry.get_mesh().vertices, vertex);
    return glm::dvec3{p.x, p.y, p.z};
}

// The upper end of a solid is its lower end scaled about a point: each side gets a slope of its own, and stays in a plane.
class Taper
{
public:
    double     scale {1.0};
    glm::dvec2 center{0.0};
};

// The region in (x, -z), from y = 0 up to the height, as extrude_region of the geometry graph makes it: ends of convex
// pieces, a quad for each edge, tags, and texture coordinates (x, z) on the ends.
[[nodiscard]] auto make_solid(const Region_2d& region, const double height, const Taper& taper = {}) -> Geometry_ptr
{
    Geometry_ptr  geometry = std::make_unique<Geometry>("solid");
    GEO::Mesh&    mesh     = geometry->get_mesh();
    Region_pieces pieces;
    EXPECT_EQ(region_convex_pieces(region, pieces, 1.0), Region_status::ok);
    const GEO::index_t count = static_cast<GEO::index_t>(region.get_points().size());
    mesh.vertices.set_single_precision();
    mesh.vertices.create_vertices(2 * count);
    for (GEO::index_t i = 0; i < count; ++i) {
        const glm::dvec2 p = region_to_meters(region.get_points()[i]);
        set_pointf(mesh.vertices, i,         GEO::vec3f{static_cast<float>(p.x), 0.0f,                       static_cast<float>(-p.y)});
        const glm::dvec2 q = taper.center + (taper.scale * (p - taper.center));
        set_pointf(mesh.vertices, i + count, GEO::vec3f{static_cast<float>(q.x), static_cast<float>(height), static_cast<float>(-q.y)});
    }
    std::vector<GEO::index_t> bottom;
    std::vector<GEO::index_t> top;
    std::vector<GEO::index_t> side;
    std::vector<GEO::index_t> hole;
    const auto add_end = [&](const GEO::index_t offset, const End end, std::vector<GEO::index_t>& out_facets) {
        const bool is_reversed = (end == End::bottom);
        for (const std::vector<uint32_t>& piece : pieces.pieces) {
            const GEO::index_t size  = static_cast<GEO::index_t>(piece.size());
            const GEO::index_t facet = mesh.facets.create_polygon(size);
            for (GEO::index_t i = 0; i < size; ++i) {
                const GEO::index_t vertex = piece[is_reversed ? (size - 1 - i) : i] + offset;
                mesh.facets.set_vertex(facet, i, vertex);
                const GEO::vec3f p = get_pointf(mesh.vertices, vertex);
                geometry->get_attributes().corner_texcoord_0.set(mesh.facets.corner(facet, i), GEO::vec2f{p.x, p.z});
            }
            out_facets.push_back(facet);
        }
    };
    add_end(0,     End::bottom, bottom);
    add_end(count, End::top,    top);
    for (const Region_loop& loop : region.get_loops()) {
        for (uint32_t i = 0; i < loop.point_count; ++i) {
            const GEO::index_t a = loop.first_point + i;
            const GEO::index_t b = loop.first_point + ((i + 1) % loop.point_count);
            ((loop.kind == Region_loop_kind::hole) ? hole : side).push_back(mesh.facets.create_quad(a, b, b + count, a + count));
        }
    }
    geometry->process({.flags = Geometry::process_flag_connect | Geometry::process_flag_build_edges});
    geometry->add_facet_tag(bottom, "bottom");
    geometry->add_facet_tag(top,    "top");
    geometry->add_facet_tag(side,   "side");
    if (!hole.empty()) {
        geometry->add_facet_tag(hole, "hole");
    }
    return geometry;
}

[[nodiscard]] auto get_report(const Geometry& geometry) -> Mesh_report
{
    Mesh_report_scratch scratch;
    Mesh_report         report;
    compute_mesh_report(geometry, scratch, report);
    return report;
}

[[nodiscard]] auto select_edges(const Geometry& geometry, const Selection_rule_ptr& rule) -> std::set<Selection_edge>
{
    Selection_scratch           scratch;
    std::vector<Selection_edge> edges;
    std::vector<std::string>    missing;
    evaluate_edges(*rule, geometry, scratch, edges, missing);
    return {edges.begin(), edges.end()};
}

[[nodiscard]] auto select_facets(const Geometry& geometry, const Selection_rule_ptr& rule) -> std::set<GEO::index_t>
{
    Selection_scratch         scratch;
    std::vector<GEO::index_t> facets;
    std::vector<std::string>  missing;
    evaluate_facets(*rule, geometry, scratch, facets, missing);
    return {facets.begin(), facets.end()};
}

[[nodiscard]] auto rule_uprights(const Edge_bend bend = Edge_bend::convex) -> Selection_rule_ptr
{
    return select_both(select_between(select_tag("side"), select_tag("side")), select_sharp(30.0, bend));
}

[[nodiscard]] auto rule_outer_rim() -> Selection_rule_ptr
{
    return select_between(select_tag("top"), select_tag("side"));
}

[[nodiscard]] auto get_unit_normal(const Geometry& geometry, const GEO::index_t facet) -> glm::dvec3
{
    const GEO::Mesh& mesh  = geometry.get_mesh();
    const glm::dvec3 first = get_position(geometry, mesh.facets.vertex(facet, 0));
    glm::dvec3       sum{0.0};
    for (GEO::index_t i = 1; (i + 1) < mesh.facets.nb_corners(facet); ++i) {
        sum += glm::cross(get_position(geometry, mesh.facets.vertex(facet, i)) - first, get_position(geometry, mesh.facets.vertex(facet, i + 1)) - first);
    }
    return glm::normalize(sum);
}

// Strictly, as a level kit mesh asks.
[[nodiscard]] auto count_concave_facets(const Geometry& geometry) -> int
{
    const GEO::Mesh& mesh  = geometry.get_mesh();
    int              count = 0;
    for (const GEO::index_t facet : mesh.facets) {
        const glm::dvec3   normal    = get_unit_normal(geometry, facet);
        const GEO::index_t n         = mesh.facets.nb_corners(facet);
        bool               is_convex = true;
        for (GEO::index_t i = 0; i < n; ++i) {
            const glm::dvec3 ab = get_position(geometry, mesh.facets.vertex(facet, (i + 1) % n)) - get_position(geometry, mesh.facets.vertex(facet, i));
            const glm::dvec3 bc = get_position(geometry, mesh.facets.vertex(facet, (i + 2) % n)) - get_position(geometry, mesh.facets.vertex(facet, (i + 1) % n));
            is_convex = is_convex && (glm::dot(glm::cross(ab, bc), normal) > (1.0e-6 * glm::length(ab) * glm::length(bc)));
        }
        count += is_convex ? 0 : 1;
    }
    return count;
}

// Closed, inside of the bounds, and every facet that is not new faces as one of the source in the same plane did, with its tags.
[[nodiscard]] auto describe_damage(const Geometry& source, const Geometry& result) -> std::string
{
    const Mesh_report before = get_report(source);
    const Mesh_report after  = get_report(result);
    if (!after.closed || (after.components.size() != before.components.size()) || (after.genus != before.genus)) {
        return "the result is not closed as the source is";
    }
    for (int i = 0; i < 3; ++i) {
        if ((after.bounds_min[i] < (before.bounds_min[i] - c_epsilon)) || (after.bounds_max[i] > (before.bounds_max[i] + c_epsilon))) {
            return "a point is outside of the bounds";
        }
    }
    const uint64_t new_tags = result.get_facet_tag_names().get_mask(c_tag_bevel) | result.get_facet_tag_names().get_mask(c_tag_rim);
    for (const GEO::index_t facet : result.get_mesh().facets) {
        const uint64_t tags = result.get_facet_tags()[facet];
        if ((tags & new_tags) != 0) {
            continue;
        }
        const glm::dvec3 normal   = get_unit_normal(result, facet);
        bool             is_found = false;
        for (const GEO::index_t old : source.get_mesh().facets) {
            const glm::dvec3 old_normal = get_unit_normal(source, old);
            const glm::dvec3 on_plane   = get_position(source, source.get_mesh().facets.vertex(old, 0));
            bool             is_same    = (source.get_facet_tags()[old] == tags) && (glm::dot(normal, old_normal) > 0.9999);
            for (GEO::index_t i = 0; is_same && (i < result.get_mesh().facets.nb_corners(facet)); ++i) {
                is_same = std::abs(glm::dot(get_position(result, result.get_mesh().facets.vertex(facet, i)) - on_plane, old_normal)) < c_epsilon;
            }
            if (is_same) {
                is_found = true;
                break;
            }
        }
        if (!is_found) {
            return "facet " + std::to_string(facet) + " is turned over or has left its plane";
        }
    }
    return {};
}

[[nodiscard]] auto get_distance_to_line(const glm::dvec3& p, const glm::dvec3& a, const glm::dvec3& b) -> double
{
    return glm::length(glm::cross(p - a, glm::normalize(b - a)));
}

// The corners of each edge facet are `width` from the line of one of the edges.
[[nodiscard]] auto get_largest_width_error(const Geometry& source, const std::set<Selection_edge>& edges, const Geometry& result, const std::vector<GEO::index_t>& edge_facets, const double width) -> double
{
    double worst = 0.0;
    for (const GEO::index_t facet : edge_facets) {
        double least = std::numeric_limits<double>::max();
        for (const Selection_edge& edge : edges) {
            double error = 0.0;
            for (GEO::index_t i = 0; i < result.get_mesh().facets.nb_corners(facet); ++i) {
                const glm::dvec3 p = get_position(result, result.get_mesh().facets.vertex(facet, i));
                error = std::max(error, std::abs(get_distance_to_line(p, get_position(source, edge.first), get_position(source, edge.second)) - width));
            }
            least = std::min(least, error);
        }
        worst = std::max(worst, least);
    }
    return worst;
}

// The ends have texture coordinates (x, z) still.
[[nodiscard]] auto get_largest_texcoord_error(const Geometry& result) -> double
{
    const uint64_t ends  = result.get_facet_tag_names().get_mask("top") | result.get_facet_tag_names().get_mask("bottom");
    const uint64_t bevel = result.get_facet_tag_names().get_mask(c_tag_bevel);
    double         worst = 0.0;
    for (const GEO::index_t facet : result.get_mesh().facets) {
        if (((result.get_facet_tags()[facet] & ends) == 0) || ((result.get_facet_tags()[facet] & bevel) != 0)) {
            continue;
        }
        for (const GEO::index_t corner : result.get_mesh().facets.corners(facet)) {
            const glm::dvec3 p  = get_position(result, result.get_mesh().facet_corners.vertex(corner));
            const GEO::vec2f uv = result.get_attributes().corner_texcoord_0.get(corner);
            worst = std::max({worst, std::abs(uv.x - p.x), std::abs(uv.y - p.z)});
        }
    }
    return worst;
}

[[nodiscard]] auto get_tagged_area(const Geometry& geometry, const char* const tag) -> double
{
    double area = 0.0;
    for (const GEO::index_t facet : select_facets(geometry, select_tag(tag))) {
        const glm::dvec3 first = get_position(geometry, geometry.get_mesh().facets.vertex(facet, 0));
        for (GEO::index_t i = 1; (i + 1) < geometry.get_mesh().facets.nb_corners(facet); ++i) {
            area += 0.5 * glm::length(glm::cross(
                get_position(geometry, geometry.get_mesh().facets.vertex(facet, i))     - first,
                get_position(geometry, geometry.get_mesh().facets.vertex(facet, i + 1)) - first
            ));
        }
    }
    return area;
}

[[nodiscard]] auto bevel(const Geometry& source, const std::set<Selection_edge>& edges, const Bevel_edges_options& options, Bevel_edges_result& report) -> Geometry_ptr
{
    Geometry_ptr result = std::make_unique<Geometry>("bevel");
    operation::bevel_edges(source, *result, edges, options, &report);
    return result;
}

// The largest width for which every edge of the outline keeps a length, when the region shrinks or its corners are cut.
[[nodiscard]] auto get_room(const Region_2d& region) -> double
{
    double room = std::numeric_limits<double>::max();
    for (const Region_loop& loop : region.get_loops()) {
        const auto at = [&](const uint32_t i) -> glm::dvec2 { return region_to_meters(region.get_points()[loop.first_point + (i % loop.point_count)]); };
        for (uint32_t i = 0; i < loop.point_count; ++i) {
            const glm::dvec2 edge     = at(i + 2) - at(i + 1);
            const glm::dvec2 before   = at(i + 1) - at(i);
            const glm::dvec2 after    = at(i + 3) - at(i + 2);
            const auto       get_turn = [](const glm::dvec2& u, const glm::dvec2& v) -> double { return std::abs(std::atan2((u.x * v.y) - (u.y * v.x), glm::dot(u, v))); };
            const double     turn     = std::max(get_turn(before, edge), get_turn(edge, after));
            room = std::min(room, glm::length(edge) / (2.0 * std::max(1.0, std::tan(0.5 * turn))));
        }
    }
    return room;
}

// The amount at which the ends of the bevels of uprights use up an edge of the outline: each end takes the amount of it.
[[nodiscard]] auto get_upright_room(const Geometry& solid, const Region_2d& region, const std::set<Selection_edge>& uprights) -> double
{
    std::set<GEO::index_t> ends;
    for (const Selection_edge& edge : uprights) {
        ends.insert(edge.first);
        ends.insert(edge.second);
    }
    double room = std::numeric_limits<double>::max();
    for (const Region_loop& loop : region.get_loops()) {
        for (uint32_t i = 0; i < loop.point_count; ++i) {
            const GEO::index_t a     = loop.first_point + i;
            const GEO::index_t b     = loop.first_point + ((i + 1) % loop.point_count);
            const int          count = (ends.contains(a) ? 1 : 0) + (ends.contains(b) ? 1 : 0);
            if (count > 0) {
                room = std::min(room, glm::distance(get_position(solid, a), get_position(solid, b)) / static_cast<double>(count));
            }
        }
    }
    return room;
}

// A star or a polygon with up to three holes, every width of whose walls is at least some centimeters.
[[nodiscard]] auto make_random_plate(std::mt19937& random) -> Region_2d
{
    const auto              next  = [&random](const double low, const double high) -> double { return low + ((high - low) * (static_cast<double>(random()) / 4294967296.0)); };
    const int               count = 4 + static_cast<int>(random() % 7);
    const double            start = next(0.0, 1.0);
    const bool              is_star = (random() % 2) == 0;
    std::vector<glm::dvec2> points;
    for (int i = 0; i < count; ++i) {
        const double turn = start + ((static_cast<double>(i) + next(-0.2, 0.2)) / static_cast<double>(count));
        points.push_back((is_star ? next(0.5, 1.0) : 1.0) * region_direction(turn - std::floor(turn)));
    }
    Region_2d region = make_region(points);
    for (int i = 0, hole_count = static_cast<int>(random() % 4); i < hole_count; ++i) {
        const glm::dvec2 center = 0.24 * region_direction(static_cast<double>(i) / 3.0);
        const Region_2d  cutter = ((random() % 2) == 0)
            ? make_circle(center, next(0.05, 0.14), 0.002)
            : make_rectangle(center.x - 0.1, center.y - next(0.04, 0.1), center.x + 0.1, center.y + 0.08);
        region = combine(Region_operation::difference, region, cutter);
    }
    return region;
}

} // anonymous namespace


// Widths far below the size of the pieces: the topology is right when nothing folds as the width leaves zero.
TEST(BevelPlates, random_plates)
{
    std::mt19937 random{11};
    int          bevel_count = 0;
    int          round_count = 0;
    for (int i = 0; i < 60; ++i) {
        const Region_2d    region = make_random_plate(random);
        const Geometry_ptr solid  = make_solid(region, 0.5);
        const double       room   = std::min(0.04, get_room(region));
        const float        width  = static_cast<float>(room * c_width_share * (0.1 + (0.9 * (static_cast<double>(random()) / 4294967296.0))));
        Region_2d          shrunk; // what the top is without its rims
        ASSERT_EQ(region_offset(region, {.delta = -static_cast<double>(width), .join = Region_join::miter, .miter_limit = 100.0}, shrunk), Region_status::ok);
        if ((shrunk.get_points().size() != region.get_points().size()) || (shrunk.get_loops().size() != region.get_loops().size())) {
            continue; // a wall is thinner than two widths
        }
        for (const auto& [name, rule] : {
            std::pair{"top", select_tag("top")}, std::pair{"outer rim", rule_outer_rim()}, std::pair{"uprights", rule_uprights()},
            std::pair{"rim and uprights", select_either(rule_outer_rim(), rule_uprights())}, std::pair{"both ends", select_either(select_tag("top"), select_tag("bottom"))},
            std::pair{"all uprights", rule_uprights(Edge_bend::both)}, std::pair{"all", select_sharp(5.0, Edge_bend::both)}
        }) {
            const std::set<Selection_edge> edges = select_edges(*solid, rule);
            for (const bool loop_slide : {true, false}) {
                SCOPED_TRACE(testing::Message{} << "plate " << i << ", " << name << ", width " << width << ", slide " << loop_slide);
                const int          segments = 1 + static_cast<int>(random() % 3);
                Bevel_edges_result report;
                const Geometry_ptr result   = bevel(*solid, edges, {.amount = width, .loop_slide = loop_slide, .segments = segments}, report);
                EXPECT_EQ(report.beveled_edges, edges.size());
                EXPECT_EQ(describe_damage(*solid, *result), std::string{});
                EXPECT_LT(get_largest_texcoord_error(*result), c_texcoord_epsilon);
                if (std::string{name}.find("all") == std::string::npos) { // a bevel of a concave edge fills it
                    EXPECT_LT(get_report(*result).volume.value(), get_report(*solid).volume.value());
                }
                if (segments == 1) {
                    EXPECT_EQ(count_concave_facets(*result), 0);
                    EXPECT_LT(get_largest_width_error(*solid, edges, *result, report.edge_facets, static_cast<double>(width)), 1.0e-5);
                }
                if (std::string{name} == "top") {
                    EXPECT_NEAR(get_tagged_area(*result, "top"), region_area(shrunk), 2.0e-5);
                }
                ++bevel_count;
                round_count += (segments > 1) ? 1 : 0;
            }
        }
    }
    EXPECT_GT(bevel_count, 700);
    EXPECT_GT(round_count, 400);
}

// The limit of each bevel from both sides, and of a second bevel of the bevelled plate.
TEST(BevelPlates, limit_of_random_plates)
{
    std::mt19937 random{23};
    int          limit_count   = 0;
    int          careful_count = 0;
    int          second_count  = 0;
    int          upright_count = 0;
    int          below_outline_count = 0; // the pieces of an end limit the bevel before the outline does
    const auto rules = [](const bool has_hole) -> std::vector<std::pair<const char*, Selection_rule_ptr>> {
        std::vector<std::pair<const char*, Selection_rule_ptr>> list{
            std::pair{"top", select_tag("top")}, std::pair{"outer rim", rule_outer_rim()}, std::pair{"uprights", rule_uprights()},
            std::pair{"rim and uprights", select_either(rule_outer_rim(), rule_uprights())}, std::pair{"both ends", select_either(select_tag("top"), select_tag("bottom"))},
            std::pair{"all uprights", rule_uprights(Edge_bend::both)}, std::pair{"all", select_sharp(5.0, Edge_bend::both)}
        };
        if (has_hole) {
            list.push_back(std::pair{"hole", select_tag("hole")});
        }
        return list;
    };
    for (int i = 0; i < 40; ++i) {
        const Region_2d    region = make_random_plate(random);
        const Geometry_ptr solid  = make_solid(region, 0.5);
        const bool         has_hole = region.get_loops().size() > 1;
        for (const auto& [name, rule] : rules(has_hole)) {
            const std::set<Selection_edge> edges = select_edges(*solid, rule);
            for (const bool loop_slide : {true, false}) {
                const int segments = 1 + static_cast<int>(random() % 3);
                SCOPED_TRACE(testing::Message{} << "plate " << i << ", " << name << ", slide " << loop_slide << ", segments " << segments);
                const bevel_limit_test::Limit_check check = bevel_limit_test::check_limit(*solid, edges, {.loop_slide = loop_slide, .segments = segments});
                ASSERT_TRUE(check.has_limit);
                EXPECT_EQ(check.problem, std::string{});
                EXPECT_FALSE(check.is_careful) << "limit " << check.report.amount_limit;
                ++limit_count;
                careful_count += check.is_careful ? 1 : 0;
                if ((std::string{name} == "uprights") || (std::string{name} == "all uprights")) {
                    ++upright_count;
                    below_outline_count += (check.report.amount_limit < (0.999 * get_upright_room(*solid, region, edges))) ? 1 : 0;
                }
                if ((std::string{name} != "uprights") || !check.problem.empty()) {
                    continue;
                }
                // The rim of the plate whose uprights are bevelled at half of their limit.
                Bevel_edges_result report;
                const Geometry_ptr first = bevel(*solid, edges, {.amount = 0.5f * check.report.amount_limit, .loop_slide = loop_slide, .segments = segments}, report);
                const bevel_limit_test::Limit_check second = bevel_limit_test::check_limit(*first, select_edges(*first, select_tag("top")), {.loop_slide = loop_slide});
                ASSERT_TRUE(second.has_limit);
                EXPECT_EQ(second.problem, std::string{}) << "the second bevel";
                EXPECT_FALSE(second.is_careful) << "the second bevel, limit " << second.report.amount_limit;
                ++second_count;
            }
        }
    }
    EXPECT_GT(limit_count, 500);
    EXPECT_GT(second_count, 70);
    EXPECT_EQ(careful_count, 0);
    EXPECT_GT(upright_count, 150);
    EXPECT_LE(below_outline_count, 6); // 4; more without the choice of the chain end by the limit
}

// Plates whose sides slope, each by its own angle, and whose holes widen upward: at every vertex of an end the edges
// of the end reach the sloped edge between them at two places (doc/erhe/geometry.md "Bevel corners").
TEST(BevelPlates, tapered_plates)
{
    std::mt19937 random{31};
    int          bevel_count = 0;
    int          limit_count = 0;
    std::size_t  sliver_count = 0; // where a hole is round, the two bevels of a vertex end almost at one place
    const auto next = [&random](const double low, const double high) -> double { return low + ((high - low) * (static_cast<double>(random()) / 4294967296.0)); };
    for (int i = 0; i < 40; ++i) {
        const Region_2d    region   = make_random_plate(random);
        const Taper        taper{.scale = next(0.7, 0.92), .center = glm::dvec2{next(-0.3, 0.3), next(-0.3, 0.3)}};
        const Geometry_ptr solid    = make_solid(region, 0.4, taper);
        const bool         has_hole = region.get_loops().size() > 1;
        std::vector<std::pair<const char*, Selection_rule_ptr>> rules{
            std::pair{"top", select_tag("top")}, std::pair{"outer rim", rule_outer_rim()}, std::pair{"bottom", select_tag("bottom")},
            std::pair{"rim and uprights", select_either(rule_outer_rim(), rule_uprights())}, std::pair{"both ends", select_either(select_tag("top"), select_tag("bottom"))},
            std::pair{"all", select_sharp(5.0, Edge_bend::both)}
        };
        if (has_hole) {
            rules.push_back(std::pair{"hole", select_tag("hole")});
        }
        for (const auto& [name, rule] : rules) {
            const std::set<Selection_edge> edges = select_edges(*solid, rule);
            for (const bool loop_slide : {true, false}) {
                const int segments = 1 + static_cast<int>(random() % 3);
                SCOPED_TRACE(testing::Message{} << "plate " << i << ", " << name << ", slide " << loop_slide << ", segments " << segments);
                const Bevel_edges_options options{.loop_slide = loop_slide, .segments = segments, .between = Bevel_between::planar};
                const bevel_limit_test::Limit_check check = bevel_limit_test::check_limit(*solid, edges, options, bevel_limit_test::Vertex_facets::planar);
                ASSERT_TRUE(check.has_limit);
                EXPECT_EQ(check.problem, std::string{});
                sliver_count += check.slivers;
                ++limit_count;
                if (!check.problem.empty()) {
                    continue;
                }
                Bevel_edges_options some = options;
                some.amount = std::min(0.02f, 0.5f * check.report.amount_limit);
                Bevel_edges_result report;
                const Geometry_ptr result = bevel(*solid, edges, some, report);
                EXPECT_EQ(report.beveled_edges, edges.size());
                EXPECT_EQ(describe_damage(*solid, *result), std::string{});
                EXPECT_LT(get_largest_texcoord_error(*result), c_texcoord_epsilon);
                if ((segments == 1) && !loop_slide) {
                    EXPECT_LT(get_largest_width_error(*solid, edges, *result, report.edge_facets, static_cast<double>(some.amount)), 1.0e-5 + (bevel_limit_test::c_one_place_width * static_cast<double>(some.amount)));
                }
                ++bevel_count;
            }
        }
    }
    EXPECT_GT(bevel_count, 450);
    EXPECT_GT(limit_count, 450);
    EXPECT_EQ(sliver_count, 0u);
}
