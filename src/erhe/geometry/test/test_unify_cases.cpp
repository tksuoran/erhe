// The cases of doc/plans/geometry_graph/one_implementation.md (X1, X2, ... are its rows): what a tool that drags at a
// fixed topology and commits with the clamp needs of extrude_faces(), inset_faces() and bevel_edges().
#include "solid_case_tools.hpp"

#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/facet_tags.hpp"
#include "erhe_geometry/operation/bevel_edges.hpp"
#include "erhe_geometry/operation/extrude_faces.hpp"
#include "erhe_geometry/operation/geometry_operation.hpp"
#include "erhe_geometry/operation/inset_faces.hpp"
#include "erhe_geometry/operation/subdivision/catmull_clark_subdivision.hpp"

#include <geogram/mesh/mesh.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <memory>
#include <set>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

using erhe::geometry::Geometry;
using erhe::geometry::operation::Bevel_edges_options;
using erhe::geometry::operation::Bevel_edges_result;
using erhe::geometry::operation::Bevel_overlap;
using erhe::geometry::operation::Component_remap;
using erhe::geometry::operation::Detached_facets;
using erhe::geometry::operation::Extrude_faces_options;
using erhe::geometry::operation::Extrude_faces_result;
using erhe::geometry::operation::Extrude_mode;
using erhe::geometry::operation::Extrude_overlap;
using erhe::geometry::operation::Extrude_sharing;
using erhe::geometry::operation::Geometry_component_selection;
using erhe::geometry::operation::Inset_faces_options;
using erhe::geometry::operation::Inset_faces_result;
using erhe::geometry::operation::Inset_overlap;
using erhe::geometry::operation::Limit_cause;
using erhe::geometry::get_pointf;
using erhe::geometry::set_pointf;
using namespace solid_case;

namespace {

const float infinity = std::numeric_limits<float>::infinity();

// ---------------------------------------------------------------- shapes

// A box of 2 with a square of 1 in the middle of its top (tag panel), in a frame of four quads (tag top).
[[nodiscard]] auto make_panel_box() -> Shape
{
    Shape shape = make_prism(rectangle(2.0, 2.0), 2.0, Caps::ngon);
    shape.facets.resize(4);
    shape.tags.resize(4);
    for (const Vec2& p : {Vec2{0.5, 0.5}, Vec2{1.5, 0.5}, Vec2{1.5, 1.5}, Vec2{0.5, 1.5}}) {
        shape.points.push_back(Vec3{p.x, p.y, 2.0});
    }
    for (int i = 0; i < 4; ++i) {
        const int j = (i + 1) % 4;
        shape.add({4 + i, 4 + j, 8 + j, 8 + i}, "top");
    }
    shape.add({8, 9, 10, 11}, "panel");
    shape.add({3, 2, 1, 0}, "bottom");
    return shape;
}

const Shape box     = make_prism(rectangle(2.0, 2.0), 2.0, Caps::ngon); // s0 is y = 0, s1 x = 2, s2 y = 2, s3 x = 0
const Shape l_prism = make_prism(l_outline(), 2.0, Caps::ngon);
// An L whose one arm is 1 wide and the other 2: at its inset limit of 0.5 the thin arm is used up and the wide one is left.
const Shape uneven_l = make_prism(Outline{{0.0, 0.0}, {3.0, 0.0}, {3.0, 2.0}, {1.0, 2.0}, {1.0, 3.0}, {0.0, 3.0}}, 2.0, Caps::ngon);

// ---------------------------------------------------------------- running

class Run
{
public:
    Shape                     result;
    std::unique_ptr<Geometry> geometry;
};

class Extrude_run : public Run { public: Extrude_faces_result report; };
class Inset_run   : public Run { public: Inset_faces_result   report; Geometry_component_selection selection; };
class Bevel_run   : public Run { public: Bevel_edges_result   report; Geometry_component_selection selection; };

[[nodiscard]] auto extrude(const Shape& source, const Facet_set& facets, const Extrude_mode mode, const double distance, const Extrude_overlap overlap = Extrude_overlap::allow) -> Extrude_run
{
    Extrude_run                     run;
    const std::unique_ptr<Geometry> geometry = to_geometry(source);
    run.geometry = std::make_unique<Geometry>("extrude");
    erhe::geometry::operation::extrude_faces(*geometry, *run.geometry, facets, Extrude_faces_options{.mode = mode, .distance = static_cast<float>(distance), .overlap = overlap}, &run.report);
    run.result = to_shape(*run.geometry);
    return run;
}

[[nodiscard]] auto inset(const Shape& source, const Facet_set& facets, Inset_faces_options options, const double thickness, const Inset_overlap overlap = Inset_overlap::allow) -> Inset_run
{
    Inset_run                       run;
    const std::unique_ptr<Geometry> geometry = to_geometry(source);
    Geometry_component_selection    taken;
    taken.facets = facets;
    Component_remap remap{&taken, &run.selection};
    options.thickness = static_cast<float>(thickness);
    options.overlap   = overlap;
    run.geometry = std::make_unique<Geometry>("inset");
    erhe::geometry::operation::inset_faces(*geometry, *run.geometry, facets, options, &run.report, &remap);
    run.result = to_shape(*run.geometry);
    return run;
}

[[nodiscard]] auto bevel(const Shape& source, const Edge_set& edges, const double amount, const Bevel_overlap overlap = Bevel_overlap::allow) -> Bevel_run
{
    Bevel_run                       run;
    const std::unique_ptr<Geometry> geometry = to_geometry(source);
    Geometry_component_selection    taken;
    taken.edges = edges;
    Component_remap remap{&taken, &run.selection};
    run.geometry = std::make_unique<Geometry>("bevel");
    erhe::geometry::operation::bevel_edges(*geometry, *run.geometry, edges, Bevel_edges_options{.amount = static_cast<float>(amount), .overlap = overlap}, &run.report, &remap);
    run.result = to_shape(*run.geometry);
    return run;
}

// ---------------------------------------------------------------- checks

[[nodiscard]] auto facet_area(const Shape& shape, const std::size_t facet) -> double
{
    return 0.5 * GEO::length(newell(shape, shape.facets[facet]));
}

[[nodiscard]] auto surface_area(const Shape& shape) -> double
{
    double sum = 0.0;
    for (std::size_t f = 0; f < shape.facets.size(); ++f) {
        sum += facet_area(shape, f);
    }
    return sum;
}

// What a viewer sees of the dragged mesh is what the committed one holds: every vertex of the commit is where a vertex of
// the drag is, and volume and area are the same (facets without area of the drag show nothing).
[[nodiscard]] auto check_same_surface(const Shape& dragged, const Shape& committed) -> Problems
{
    Problems problems;
    for (std::size_t v = 0; v < committed.points.size(); ++v) {
        const bool found = std::ranges::any_of(dragged.points, [&](const Vec3& p) { return GEO::length(p - committed.points[v]) < 2e-5; });
        if (!found) {
            std::ostringstream out;
            out << "vertex " << v << " of the commit at " << committed.points[v].x << ", " << committed.points[v].y << ", " << committed.points[v].z << " is no vertex of the drag";
            problems.push_back(out.str());
        }
    }
    if (std::abs(volume(dragged) - volume(committed)) > 1e-4) {
        problems.push_back("volume " + std::to_string(volume(dragged)) + " dragged, " + std::to_string(volume(committed)) + " committed");
    }
    if (std::abs(surface_area(dragged) - surface_area(committed)) > 1e-4) {
        problems.push_back("area " + std::to_string(surface_area(dragged)) + " dragged, " + std::to_string(surface_area(committed)) + " committed");
    }
    return problems;
}

// A selection names elements that the mesh has, and facets with an area.
[[nodiscard]] auto check_selection(const Run& run, const Geometry_component_selection& selection) -> Problems
{
    Problems         problems;
    const GEO::Mesh& mesh = run.geometry->get_mesh();
    for (const GEO::index_t facet : selection.facets) {
        if (facet >= mesh.facets.nb()) {
            problems.push_back("facet " + std::to_string(facet) + " of the selection is none of the mesh");
        } else if (facet_area(run.result, facet) < 1e-9) {
            problems.push_back("facet " + std::to_string(facet) + " of the selection has no area");
        }
    }
    for (const GEO::index_t vertex : selection.vertices) {
        if (vertex >= mesh.vertices.nb()) {
            problems.push_back("vertex " + std::to_string(vertex) + " of the selection is none of the mesh");
        }
    }
    for (const std::pair<GEO::index_t, GEO::index_t>& edge : selection.edges) {
        if ((edge.first >= mesh.vertices.nb()) || (edge.second >= mesh.vertices.nb()) || (run.geometry->get_edge(edge.first, edge.second) == GEO::NO_EDGE)) {
            problems.push_back("edge " + std::to_string(edge.first) + ", " + std::to_string(edge.second) + " of the selection is none of the mesh");
        }
    }
    return problems;
}

// Texture coordinates equal to the bit.
[[nodiscard]] auto has_same_texcoords(const Shape& a, const Shape& b) -> bool
{
    if (a.texcoords.size() != b.texcoords.size()) {
        return false;
    }
    for (std::size_t f = 0; f < a.texcoords.size(); ++f) {
        if (a.texcoords[f].size() != b.texcoords[f].size()) {
            return false;
        }
        for (std::size_t i = 0; i < a.texcoords[f].size(); ++i) {
            if ((a.texcoords[f][i].x != b.texcoords[f][i].x) || (a.texcoords[f][i].y != b.texcoords[f][i].y)) {
                return false;
            }
        }
    }
    return true;
}

[[nodiscard]] auto as_set(const std::vector<GEO::index_t>& list) -> Facet_set
{
    return Facet_set{list.begin(), list.end()};
}

// The signed distance that the plane of the facets with the tag has moved along its source normal.
[[nodiscard]] auto plane_move(const Shape& source, const Shape& result, const std::string& tag) -> double
{
    const Facet_set    facets = facets_of(source, tag);
    const std::size_t  facet  = *facets.begin();
    const Vec3         normal = unit(newell(source, source.facets[facet]));
    return GEO::dot(result.points[result.facets[facet][0]] - source.points[source.facets[facet][0]], normal);
}

// ---------------------------------------------------------------- the free drag of a tool

// What a tool holds between the first move of a free extrude and its commit.
class Drag
{
public:
    std::unique_ptr<Geometry> source;
    std::unique_ptr<Geometry> geometry;
    Facet_set                 facets;
    Detached_facets           detached;

    // Every moved vertex to the place that `to` gives for the place it started at.
    void move(const std::function<Vec3(const Vec3&)>& to)
    {
        GEO::Mesh& mesh = geometry->get_mesh();
        for (std::size_t i = 0; i < detached.moved_vertices.size(); ++i) {
            const GEO::vec3f from  = get_pointf(source->get_mesh().vertices, detached.origins[i]);
            const Vec3       place = to(Vec3{from.x, from.y, from.z});
            set_pointf(mesh.vertices, detached.moved_vertices[i], GEO::vec3f{static_cast<float>(place.x), static_cast<float>(place.y), static_cast<float>(place.z)});
        }
    }

    void finish()
    {
        erhe::geometry::operation::finish_detached_walls(*source, *geometry, facets, detached);
    }

    // The vertex that corner `corner` of the source has now.
    [[nodiscard]] auto moved(const GEO::index_t corner) const -> GEO::index_t
    {
        return geometry->get_mesh().facet_corners.vertex(corner);
    }
};

// A colour for every corner, which tells the corner.
void add_corner_colors(Geometry& geometry)
{
    for (const GEO::index_t corner : geometry.get_mesh().facet_corners) {
        geometry.get_attributes().corner_color_0.set(corner, GEO::vec4f{0.01f * static_cast<float>(corner), 0.5f, 0.25f, 1.0f});
    }
}

[[nodiscard]] auto begin_drag(std::unique_ptr<Geometry> source, const Facet_set& facets, const Extrude_sharing sharing = Extrude_sharing::vertex) -> Drag
{
    Drag drag;
    drag.source   = std::move(source);
    drag.geometry = std::make_unique<Geometry>("drag");
    drag.geometry->copy_with_transform(*drag.source, GEO::create_scaling_matrix(1.0f));
    drag.facets   = facets;
    drag.detached = erhe::geometry::operation::detach_facets_with_walls(*drag.source, *drag.geometry, facets, sharing);
    drag.finish(); // as the tool, which draws the mesh from its first step: attributes, tag and sharpness; no normal yet
    return drag;
}

[[nodiscard]] auto begin_drag(const Shape& shape, const Facet_set& facets, const Extrude_sharing sharing = Extrude_sharing::vertex) -> Drag
{
    std::unique_ptr<Geometry> source = to_geometry(shape);
    add_corner_colors(*source);
    return begin_drag(std::move(source), facets, sharing);
}

[[nodiscard]] auto position(const Geometry& geometry, const GEO::index_t vertex) -> Vec3
{
    const GEO::vec3f p = get_pointf(geometry.get_mesh().vertices, vertex);
    return Vec3{p.x, p.y, p.z};
}

// The normal of a facet from its places, by Newell; not of length 1.
[[nodiscard]] auto vector_area(const Geometry& geometry, const GEO::index_t facet) -> Vec3
{
    const GEO::Mesh& mesh = geometry.get_mesh();
    Vec3             sum{0.0, 0.0, 0.0};
    for (const GEO::index_t corner : mesh.facets.corners(facet)) {
        const GEO::index_t next = (corner + 1 < mesh.facets.corners_end(facet)) ? (corner + 1) : mesh.facets.corners_begin(facet);
        sum += 0.5 * GEO::cross(position(geometry, mesh.facet_corners.vertex(corner)), position(geometry, mesh.facet_corners.vertex(next)));
    }
    return sum;
}

// What holds for the walls of every move: the tag, the values of the edge, a normal that is the one of the places or
// none, and texture coordinates that go on from the moved edge at the scale of the source edge.
[[nodiscard]] auto check_walls(const Drag& drag) -> Problems
{
    Problems                               problems;
    const GEO::Mesh&                       source_mesh  = drag.source->get_mesh();
    const GEO::Mesh&                       mesh         = drag.geometry->get_mesh();
    const erhe::geometry::Mesh_attributes& from         = drag.source->get_attributes();
    const erhe::geometry::Mesh_attributes& attributes   = drag.geometry->get_attributes();
    const Shape                            shape        = to_shape(*drag.geometry);
    const std::string                      side{erhe::geometry::c_tag_side};
    const auto fail = [&problems](const GEO::index_t facet, const std::string& text) { problems.push_back("wall " + std::to_string(facet) + ": " + text); };
    for (GEO::index_t facet = 0; facet < source_mesh.facets.nb(); ++facet) {
        if (shape.tags[facet] != to_shape(*drag.source).tags[facet]) {
            problems.push_back("facet " + std::to_string(facet) + " has other tags than in the source");
        }
    }
    for (const erhe::geometry::operation::Extrude_wall& wall : drag.detached.walls) {
        if (shape.tags[wall.facet] != std::set<std::string>{side}) {
            fail(wall.facet, "its tags are not `side` alone");
        }
        const GEO::index_t first        = mesh.facets.corners_begin(wall.facet);
        const GEO::index_t corner_of[4] = {wall.corner_a, wall.corner_b, wall.corner_b, wall.corner_a};
        const Vec3         area         = vector_area(*drag.geometry, wall.facet);
        double             edge_sum     = 0.0;
        for (GEO::index_t i = 0; i < 4; ++i) {
            edge_sum += GEO::length(position(*drag.geometry, mesh.facet_corners.vertex(first + i)) - position(*drag.geometry, mesh.facet_corners.vertex(first + ((i + 1) % 4))));
        }
        const bool has_area = GEO::length(area) > (1e-5 * edge_sum * edge_sum);
        for (GEO::index_t i = 0; i < 4; ++i) {
            const GEO::index_t corner = first + i;
            if (from.corner_color_0.has(corner_of[i]) && (!attributes.corner_color_0.has(corner) || (attributes.corner_color_0.get(corner).x != from.corner_color_0.get(corner_of[i]).x))) {
                fail(wall.facet, "corner " + std::to_string(i) + " has not the colour of its end of the edge");
            }
            if (attributes.corner_tangent.has(corner) || attributes.corner_bitangent.has(corner)) {
                fail(wall.facet, "a tangent of the moved facet");
            }
            if (!has_area) {
                if (attributes.corner_normal.has(corner)) {
                    fail(wall.facet, "a normal on a wall without area");
                }
            } else if (!attributes.corner_normal.has(corner)) {
                fail(wall.facet, "no normal");
            } else {
                const GEO::vec3f normal = attributes.corner_normal.get(corner);
                const Vec3       stored{normal.x, normal.y, normal.z};
                if (GEO::length(stored - unit(area)) > 1e-4) {
                    fail(wall.facet, "its normal is not that of its places");
                }
            }
            if (!attributes.corner_texcoord_0.has(corner)) {
                fail(wall.facet, "corner " + std::to_string(i) + " has no texture coordinates");
            }
        }
        if (!attributes.corner_texcoord_0.has(first) || !attributes.corner_texcoord_0.has(first + 1) || !attributes.corner_texcoord_0.has(first + 2) || !attributes.corner_texcoord_0.has(first + 3)) {
            continue;
        }
        // The moved edge has the coordinates of the facet, and each upright the scale of the source edge.
        const GEO::vec2f source_edge = from.corner_texcoord_0.get(wall.corner_b) - from.corner_texcoord_0.get(wall.corner_a);
        const double     scale       = GEO::length(Vec2{source_edge.x, source_edge.y}) / GEO::length(position(*drag.source, source_mesh.facet_corners.vertex(wall.corner_b)) - position(*drag.source, source_mesh.facet_corners.vertex(wall.corner_a)));
        for (const GEO::index_t i : {GEO::index_t{0}, GEO::index_t{1}}) {
            const GEO::index_t top      = first + 3 - i;
            const GEO::vec2f   top_uv   = attributes.corner_texcoord_0.get(top);
            const GEO::vec2f   facet_uv = attributes.corner_texcoord_0.get(corner_of[i]);
            if ((top_uv.x != facet_uv.x) || (top_uv.y != facet_uv.y)) {
                fail(wall.facet, "the moved edge has other texture coordinates than the facet");
            }
            const GEO::vec2f down_uv = attributes.corner_texcoord_0.get(first + i) - top_uv;
            const double     down    = GEO::length(position(*drag.geometry, mesh.facet_corners.vertex(first + i)) - position(*drag.geometry, mesh.facet_corners.vertex(top)));
            if (!std::isfinite(down_uv.x) || !std::isfinite(down_uv.y) || (std::abs(GEO::length(Vec2{down_uv.x, down_uv.y}) - (scale * down)) > 1e-5)) {
                fail(wall.facet, "upright " + std::to_string(i) + " is " + std::to_string(GEO::length(Vec2{down_uv.x, down_uv.y})) + " long in the texture, its length at the scale of the edge is " + std::to_string(scale * down));
            }
        }
    }
    return problems;
}

// Equal to the bit: places, facets, tags, the sharpness of every edge, and normal, texture and colour of every corner.
[[nodiscard]] auto check_same_geometry(const Geometry& a, const Geometry& b) -> Problems
{
    Problems         problems;
    const GEO::Mesh& mesh_a = a.get_mesh();
    const GEO::Mesh& mesh_b = b.get_mesh();
    const Shape      shape_a = to_shape(a);
    const Shape      shape_b = to_shape(b);
    if ((shape_a.facets != shape_b.facets) || (shape_a.tags != shape_b.tags) || (mesh_a.vertices.nb() != mesh_b.vertices.nb()) || (mesh_a.edges.nb() != mesh_b.edges.nb())) {
        return {"facets, tags or counts differ"};
    }
    for (GEO::index_t vertex = 0; vertex < mesh_a.vertices.nb(); ++vertex) {
        if (GEO::length(position(a, vertex) - position(b, vertex)) != 0.0) {
            problems.push_back("vertex " + std::to_string(vertex) + " is at another place");
        }
    }
    for (const GEO::index_t edge : mesh_a.edges) {
        const GEO::index_t v0 = mesh_a.edges.vertex(edge, 0);
        const GEO::index_t v1 = mesh_a.edges.vertex(edge, 1);
        if ((b.get_edge(v0, v1) == GEO::NO_EDGE) || (a.get_edge_sharpness(v0, v1) != b.get_edge_sharpness(v0, v1))) {
            problems.push_back("edge " + std::to_string(v0) + ", " + std::to_string(v1) + " has another sharpness");
        }
    }
    const erhe::geometry::Mesh_attributes& of_a = a.get_attributes();
    const erhe::geometry::Mesh_attributes& of_b = b.get_attributes();
    const auto same = [](const auto& p, const auto& q, const GEO::index_t corner) -> bool {
        if (p.has(corner) != q.has(corner)) {
            return false;
        }
        if (!p.has(corner)) {
            return true;
        }
        const auto x = p.get(corner);
        const auto y = q.get(corner);
        for (GEO::index_t k = 0; k < x.dimension(); ++k) {
            if (x[k] != y[k]) {
                return false;
            }
        }
        return true;
    };
    for (const GEO::index_t corner : mesh_a.facet_corners) {
        if (!same(of_a.corner_normal, of_b.corner_normal, corner)) {
            problems.push_back("corner " + std::to_string(corner) + " has another normal");
        }
        if (!same(of_a.corner_texcoord_0, of_b.corner_texcoord_0, corner)) {
            problems.push_back("corner " + std::to_string(corner) + " has other texture coordinates");
        }
        if (!same(of_a.corner_color_0, of_b.corner_color_0, corner)) {
            problems.push_back("corner " + std::to_string(corner) + " has another colour");
        }
        if (!same(of_a.corner_tangent, of_b.corner_tangent, corner)) {
            problems.push_back("corner " + std::to_string(corner) + " has another tangent");
        }
    }
    for (const GEO::index_t facet : mesh_a.facets) {
        if (!same(of_a.facet_normal, of_b.facet_normal, facet)) {
            problems.push_back("facet " + std::to_string(facet) + " has another stored normal");
        }
    }
    return problems;
}

} // anonymous namespace

// ============================================================ X1: the limit is known when the drag starts

// X1a. Extrude: the limit of a sign is the same for every distance of that sign, also the least one, so the step that
// builds the topology at distance 0 tells the limit of a drag out, and one more report that of a drag in.
TEST(UnifyCases, X1a_extrude_limit_of_each_sign)
{
    const Facet_set inner = both(facets_of(l_prism, "s2"), facets_of(l_prism, "s3"));
    const Facet_set panel = facets_of(make_panel_box(), "panel");
    for (const Extrude_mode mode : {Extrude_mode::region, Extrude_mode::individual}) {
        for (const double size : {0.0, 1e-6, 0.25, 5.0}) {
            if (mode == Extrude_mode::region) {
                const Extrude_faces_result out = extrude(l_prism, inner, mode, size).report;
                EXPECT_NEAR(out.distance_limit, 1.0f, 1e-5f) << size;
                EXPECT_EQ(out.limit_cause, Limit_cause::edge) << size;
            }
            EXPECT_EQ(extrude(make_panel_box(), panel, mode, size).report.distance_limit, infinity) << size;
            if (size > 0.0) {
                const Extrude_faces_result in = extrude(make_panel_box(), panel, mode, -size).report;
                EXPECT_NEAR(in.distance_limit, 2.0f, 1e-5f) << size;
                EXPECT_EQ(in.limit_cause, Limit_cause::reach) << size;
            }
        }
    }
}

// X1b. Inset and bevel: the limit at amount 0 is that of every amount.
TEST(UnifyCases, X1b_inset_and_bevel_limit_at_zero)
{
    const Facet_set top  = facets_of(l_prism, "top");
    const float     room = inset(l_prism, top, {}, 0.0).report.thickness_limit;
    EXPECT_NEAR(room, 0.5f, 1e-5f);
    for (const double thickness : {0.1, 0.5, 3.0}) {
        EXPECT_EQ(inset(l_prism, top, {}, thickness).report.thickness_limit, room) << thickness;
    }
    const float amount = bevel(box, uprights(4), 0.0).report.amount_limit;
    EXPECT_NEAR(amount, 1.0f, 1e-5f);
    for (const double asked : {0.1, 1.0, 3.0}) {
        EXPECT_EQ(bevel(box, uprights(4), asked).report.amount_limit, amount) << asked;
    }
}

// X1c. Inset: the depth does not change the limit of a flat region, so a drag of the depth needs no new limit there.
TEST(UnifyCases, X1c_inset_limit_and_depth_of_a_flat_region)
{
    const Facet_set top = facets_of(l_prism, "top");
    for (const float depth : {-0.3f, 0.2f}) {
        EXPECT_EQ(inset(l_prism, top, Inset_faces_options{.depth = depth}, 0.0).report.thickness_limit, inset(l_prism, top, {}, 0.0).report.thickness_limit) << depth;
    }
}

// ============================================================ X2: a drag stopped at the limit shows the commit

// X2a. Extrude at a reach: the clamp stops short of it and welds nothing, so the commit is the drag bit for bit.
TEST(UnifyCases, X2a_extrude_stopped_at_a_reach)
{
    const Shape       source    = make_panel_box();
    const Facet_set   panel     = facets_of(source, "panel");
    const Extrude_run committed = extrude(source, panel, Extrude_mode::region, -3.0, Extrude_overlap::clamp);
    EXPECT_NEAR(committed.report.distance_used, -2.0f * 0.999f, 1e-6f);
    const Extrude_run dragged   = extrude(source, panel, Extrude_mode::region, committed.report.distance_used);
    EXPECT_EQ(dragged.result.facets, committed.result.facets);
    ASSERT_EQ(dragged.result.points.size(), committed.result.points.size());
    for (std::size_t v = 0; v < dragged.result.points.size(); ++v) {
        EXPECT_EQ(GEO::length(dragged.result.points[v] - committed.result.points[v]), 0.0) << v;
    }
    EXPECT_TRUE(has_same_texcoords(dragged.result, committed.result));
}

// X2b. Extrude at the room: the commit welds what the drag shows on one place.
TEST(UnifyCases, X2b_extrude_stopped_at_the_room)
{
    const Facet_set   inner     = both(facets_of(l_prism, "s2"), facets_of(l_prism, "s3"));
    const Extrude_run committed = extrude(l_prism, inner, Extrude_mode::region, 1.5, Extrude_overlap::clamp);
    EXPECT_NEAR(committed.report.distance_used, 1.0f, 1e-6f);
    const Extrude_run dragged   = extrude(l_prism, inner, Extrude_mode::region, committed.report.distance_used);
    EXPECT_NONE(check_same_surface(dragged.result, committed.result));
    EXPECT_NONE(check_closed(committed.result));
    EXPECT_NONE(check_facets(committed.result));
    EXPECT_LT(committed.result.facets.size(), dragged.result.facets.size()); // the weld took the facets without area
}

// X2c. Inset at its limit.
TEST(UnifyCases, X2c_inset_stopped_at_the_limit)
{
    const Facet_set top       = facets_of(l_prism, "top");
    const Inset_run committed = inset(l_prism, top, {}, 2.0, Inset_overlap::clamp);
    EXPECT_NEAR(committed.report.thickness_used, 0.5f, 1e-6f);
    const Inset_run dragged   = inset(l_prism, top, {}, committed.report.thickness_used);
    EXPECT_NONE(check_same_surface(dragged.result, committed.result));
    EXPECT_NONE(check_closed(committed.result));
    EXPECT_NONE(check_facets(committed.result));
}

// X2d. Bevel at its limit.
TEST(UnifyCases, X2d_bevel_stopped_at_the_limit)
{
    const Bevel_run committed = bevel(box, uprights(4), 3.0, Bevel_overlap::clamp);
    EXPECT_NEAR(committed.report.amount_used, 1.0f, 1e-6f);
    const Bevel_run dragged   = bevel(box, uprights(4), committed.report.amount_used);
    EXPECT_NONE(check_same_surface(dragged.result, committed.result));
    EXPECT_NONE(check_closed(committed.result));
    EXPECT_NONE(check_facets(committed.result));
}

// X2e. Below the limit the clamp changes nothing that shows: the commit of an ordinary drag is the drag.
TEST(UnifyCases, X2e_below_the_limit)
{
    const Facet_set top = facets_of(l_prism, "top");
    EXPECT_NONE(check_same_surface(inset(l_prism, top, {}, 0.2).result, inset(l_prism, top, {}, 0.2, Inset_overlap::clamp).result));
    EXPECT_NONE(check_same_surface(bevel(box, uprights(4), 0.3).result, bevel(box, uprights(4), 0.3, Bevel_overlap::clamp).result));
    const Extrude_run allowed = extrude(box, facets_of(box, "top"), Extrude_mode::region, 0.5);
    const Extrude_run clamped = extrude(box, facets_of(box, "top"), Extrude_mode::region, 0.5, Extrude_overlap::clamp);
    EXPECT_EQ(allowed.result.facets, clamped.result.facets);
    EXPECT_TRUE(has_same_texcoords(allowed.result, clamped.result));
}

// ============================================================ X3: the selection after a commit that welds

// X3a. Inset: the remapped selection is the inset facets that are left, each a facet with area. A face that is used up
// as a whole leaves no selection.
TEST(UnifyCases, X3a_inset_selection_after_the_weld)
{
    const Facet_set top = facets_of(uneven_l, "top");
    for (const double thickness : {0.2, 2.0}) {
        const Inset_run run = inset(uneven_l, top, {}, thickness, Inset_overlap::clamp);
        EXPECT_NEAR(run.report.thickness_used, std::min(thickness, 0.5), 1e-6) << thickness;
        EXPECT_FALSE(run.selection.facets.empty()) << thickness;
        EXPECT_NONE(check_selection(run, run.selection));
        EXPECT_EQ(run.selection.facets, as_set(run.report.inset_facets)) << thickness;
        for (const GEO::index_t facet : run.selection.facets) {
            EXPECT_FALSE(run.result.tags[facet].contains("rim")) << facet;
            EXPECT_TRUE(run.result.tags[facet].contains("top")) << facet;
        }
    }
    const Inset_run used_up = inset(l_prism, facets_of(l_prism, "top"), {}, 2.0, Inset_overlap::clamp);
    EXPECT_TRUE(used_up.selection.facets.empty());
    EXPECT_TRUE(used_up.report.inset_facets.empty());
    EXPECT_NONE(check_closed(used_up.result));
}

// X3b. Bevel: the remapped selection is the edge facets that are left, with their edges and vertices.
TEST(UnifyCases, X3b_bevel_selection_after_the_weld)
{
    for (const double amount : {0.3, 3.0}) {
        const Bevel_run run = bevel(box, uprights(4), amount, Bevel_overlap::clamp);
        EXPECT_NONE(check_selection(run, run.selection));
        EXPECT_EQ(run.selection.facets, as_set(run.report.edge_facets)) << amount;
    }
}

// X3c. Extrude: the facets taken keep their indices without a weld, and after one the walls named are walls.
TEST(UnifyCases, X3c_extrude_facets_after_the_weld)
{
    const Facet_set   inner = both(facets_of(l_prism, "s2"), facets_of(l_prism, "s3"));
    const Extrude_run below = extrude(l_prism, inner, Extrude_mode::region, 0.5, Extrude_overlap::clamp);
    for (const GEO::index_t facet : inner) {
        EXPECT_TRUE(below.result.tags[facet].contains("s2") || below.result.tags[facet].contains("s3")) << facet;
    }
    const Extrude_run over = extrude(l_prism, inner, Extrude_mode::region, 1.5, Extrude_overlap::clamp);
    for (const GEO::index_t facet : over.report.wall_facets) {
        ASSERT_LT(facet, over.result.facets.size());
        EXPECT_TRUE(over.result.tags[facet].contains(std::string{erhe::geometry::c_tag_side})) << facet;
    }
}

// ============================================================ X4: a commit at amount 0

// X4a. With the clamp, an inset of thickness and depth 0 is the source: the tool has nothing to commit.
TEST(UnifyCases, X4a_inset_of_nothing_is_the_source)
{
    const Shape     source = to_shape(*to_geometry(l_prism));
    const Inset_run run    = inset(l_prism, facets_of(l_prism, "top"), {}, 0.0, Inset_overlap::clamp);
    EXPECT_EQ(run.result.facets, source.facets);
    EXPECT_EQ(run.result.points.size(), source.points.size());
    EXPECT_TRUE(run.report.rim_facets.empty());
}

// X4b. A bevel of amount 0 and an extrusion of distance 0 keep their facets without area, with the clamp too: the
// tool tells a commit at 0 by the value and queues nothing.
TEST(UnifyCases, X4b_bevel_and_extrude_of_nothing)
{
    const Shape source = to_shape(*to_geometry(box));
    EXPECT_GT(bevel(box, uprights(4), 0.0, Bevel_overlap::clamp).result.facets.size(), source.facets.size());
    EXPECT_GT(extrude(box, facets_of(box, "top"), Extrude_mode::region, 0.0, Extrude_overlap::clamp).result.facets.size(), source.facets.size());
}

// ============================================================ X5: the group normal of the tool against region

// X5a. A flat group: its mean normal is the direction of region, so the mode of the tool keeps its result.
TEST(UnifyCases, X5a_flat_group_moves_alike)
{
    const Extrude_run run = extrude(box, facets_of(box, "top"), Extrude_mode::region, 0.5);
    EXPECT_NEAR(plane_move(to_shape(*to_geometry(box)), run.result, "top"), 0.5, 1e-6);
    for (const int vertex : run.result.facets[*facets_of(box, "top").begin()]) {
        EXPECT_NEAR(run.result.points[vertex].z, 2.5, 1e-6);
    }
}

// X5b. A group over a fold (top and one side of a box): region keeps both planes at the distance, and the vertices of
// the fold move 1.41 distances; the mean normal of the group, which the tool takes today, moves every vertex by the
// distance and each plane by 0.71 of it. This is the result that changes.
TEST(UnifyCases, X5b_group_over_a_fold)
{
    const Shape       source = to_shape(*to_geometry(box));
    const Facet_set   facets = both(facets_of(box, "top"), facets_of(box, "s1"));
    const double      d      = 0.5;
    const Extrude_run run    = extrude(box, facets, Extrude_mode::region, d);
    EXPECT_NEAR(plane_move(source, run.result, "top"), d, 1e-6);
    EXPECT_NEAR(plane_move(source, run.result, "s1"),  d, 1e-6);

    // The tool today: the same topology, every moved vertex along the mean of the two normals.
    const std::unique_ptr<Geometry> geometry = to_geometry(box);
    Geometry                        detached{"detached"};
    detached.copy_with_transform(*geometry, GEO::create_scaling_matrix(1.0f));
    const Detached_facets moved = erhe::geometry::operation::detach_facets_with_walls(*geometry, detached, facets, Extrude_sharing::vertex);
    const Vec3            mean  = unit(Vec3{1.0, 0.0, 1.0});
    Shape                 tool  = to_shape(detached);
    for (const GEO::index_t vertex : moved.moved_vertices) {
        tool.points[vertex] += d * mean;
    }
    EXPECT_EQ(tool.facets, run.result.facets); // one topology
    EXPECT_NEAR(plane_move(source, tool, "top"), d * std::sqrt(0.5), 1e-6);
    EXPECT_NEAR(plane_move(source, tool, "s1"),  d * std::sqrt(0.5), 1e-6);
}

// X5c. Two faces that touch in a point: the tool shares the copy of that point (an edge of four facets after the move),
// the library gives each face its own.
TEST(UnifyCases, X5c_faces_that_touch_in_a_point)
{
    const Shape       plate  = make_four_square_plate();
    const Facet_set   facets = both(facets_of(plate, "q0"), facets_of(plate, "q2"));
    const Extrude_run run    = extrude(plate, facets, Extrude_mode::region, 0.5);
    EXPECT_NONE(check_closed(run.result));

    const std::unique_ptr<Geometry> geometry = to_geometry(plate);
    Geometry                        detached{"detached"};
    detached.copy_with_transform(*geometry, GEO::create_scaling_matrix(1.0f));
    const Detached_facets moved = erhe::geometry::operation::detach_facets_with_walls(*geometry, detached, facets, Extrude_sharing::vertex);
    EXPECT_EQ(detached.get_mesh().vertices.nb() + 1, run.result.points.size());
    EXPECT_EQ(moved.walls.size(), run.report.wall_facets.size());
}

// ============================================================ X6: the walls of a tool that moves the facets itself

// X6. The sharpness of an edge goes along with the facet, and the walls have texture, in extrude_faces() and in what a
// tool makes of detach_facets_with_walls() and finish_detached_walls(), which it calls when the drag starts and again
// at the commit.
TEST(UnifyCases, X6_sharpness_of_moved_edges)
{
    std::unique_ptr<Geometry> source = to_geometry(box);
    source->set_edge_sharpness(4, 5, 2.0f);
    const Facet_set top = facets_of(box, "top");
    Geometry        extruded{"extrude"};
    erhe::geometry::operation::extrude_faces(*source, extruded, top, Extrude_faces_options{.mode = Extrude_mode::region, .distance = 0.5f});

    Drag drag = begin_drag(std::move(source), top);
    const GEO::index_t first = drag.source->get_mesh().facets.corners_begin(*top.begin());
    EXPECT_EQ(extruded.get_edge_sharpness(extruded.get_mesh().facet_corners.vertex(first), extruded.get_mesh().facet_corners.vertex(first + 1)), 2.0f);

    // From the first step of the drag, with walls that have no area yet.
    EXPECT_EQ(drag.geometry->get_edge_sharpness(drag.moved(first), drag.moved(first + 1)), 2.0f);
    EXPECT_TRUE (drag.geometry->get_attributes().corner_texcoord_0.has(drag.geometry->get_mesh().facets.corners_begin(drag.detached.walls.front().facet)));
    EXPECT_FALSE(drag.geometry->get_attributes().corner_normal    .has(drag.geometry->get_mesh().facets.corners_begin(drag.detached.walls.front().facet)));

    drag.move([](const Vec3& p) { return p + Vec3{0.0, 0.0, 0.5}; });
    drag.finish();
    EXPECT_EQ(drag.geometry->get_mesh().facets.nb(), extruded.get_mesh().facets.nb());
    EXPECT_EQ(drag.geometry->get_edge_sharpness(drag.moved(first), drag.moved(first + 1)), 2.0f);
    EXPECT_EQ(drag.geometry->get_edge_sharpness(4, 5), 2.0f); // the edge that stays keeps it
    EXPECT_EQ(drag.geometry->get_edge_sharpness(4, drag.moved(first)), 0.0f);
    EXPECT_NONE(check_walls(drag));
}

// ============================================================ X7: the new members of the result

// X7. The moved vertices and their directions: every distance below the limit is the place of distance 0 plus the
// distance times the direction, rounded to float, and nothing else moves.
TEST(UnifyCases, X7_moved_vertices_and_directions)
{
    const Shape     source = make_prism(regular(6, 1.0), 1.0, Caps::fan);
    const Facet_set facets = both(facets_of(source, "top"), facets_of(source, "s0"));
    for (const Extrude_mode mode : {Extrude_mode::region, Extrude_mode::individual}) {
        const Extrude_run zero = extrude(source, facets, mode, 0.0);
        ASSERT_EQ(zero.report.moved_vertices.size(), zero.report.move_directions.size());
        ASSERT_FALSE(zero.report.moved_vertices.empty());
        for (const float distance : {0.25f, -0.1f}) {
            const Extrude_run at       = extrude(source, facets, mode, distance);
            Shape             expected = zero.result;
            for (std::size_t i = 0; i < zero.report.moved_vertices.size(); ++i) {
                const Vec3 place = zero.result.points[zero.report.moved_vertices[i]] + (static_cast<double>(distance) * zero.report.move_directions[i]);
                expected.points[zero.report.moved_vertices[i]] = Vec3{static_cast<float>(place.x), static_cast<float>(place.y), static_cast<float>(place.z)};
            }
            ASSERT_EQ(at.result.facets, zero.result.facets);
            EXPECT_EQ(at.report.moved_vertices, zero.report.moved_vertices);
            for (std::size_t v = 0; v < expected.points.size(); ++v) {
                EXPECT_EQ(GEO::length(expected.points[v] - at.result.points[v]), 0.0) << v; // to the bit
            }
        }
    }
    // A clamp that welds has renumbered the vertices: it names none.
    const Facet_set   inner  = both(facets_of(l_prism, "s2"), facets_of(l_prism, "s3"));
    const Extrude_run welded = extrude(l_prism, inner, Extrude_mode::region, 1.5, Extrude_overlap::clamp);
    EXPECT_TRUE(welded.report.moved_vertices.empty());
    EXPECT_TRUE(welded.report.move_directions.empty());
    EXPECT_FALSE(extrude(l_prism, inner, Extrude_mode::region, 0.5, Extrude_overlap::clamp).report.moved_vertices.empty());
}

// ============================================================ W: the walls of a free drag (finish_detached_walls())

// W1. Moved as extrude_faces() moves, the mesh of the tool is that of extrude_faces() to the bit: walls with their
// attributes, texture, tag and normal, and the sharpness of every edge.
TEST(UnifyCases, W1_moved_along_the_normal_is_the_mesh_of_extrude_faces)
{
    const Shape plate = make_four_square_plate();
    const Shape panel = make_panel_box();
    const std::vector<std::pair<const Shape*, Facet_set>> cases{
        {&box,     facets_of(box, "top")},
        {&box,     both(facets_of(box, "top"), facets_of(box, "s1"))},   // over a fold: the facets change shape
        {&l_prism, both(facets_of(l_prism, "s2"), facets_of(l_prism, "s3"))},
        {&panel,   facets_of(panel, "panel")},
        {&plate,   both(both(facets_of(plate, "q0"), facets_of(plate, "q1")), both(facets_of(plate, "q2"), facets_of(plate, "q3")))} // a vertex inside
    };
    for (std::size_t i = 0; i < cases.size(); ++i) {
        for (const float distance : {0.5f, -0.25f}) {
            std::unique_ptr<Geometry> source = to_geometry(*cases[i].first);
            add_corner_colors(*source);
            const GEO::Mesh& source_mesh = source->get_mesh();
            for (const GEO::index_t edge : source_mesh.edges) {
                source->get_attributes().edge_sharpness.set(edge, 1.0f + static_cast<float>(edge));
            }
            Geometry extruded{"extrude"};
            erhe::geometry::operation::extrude_faces(*source, extruded, cases[i].second, Extrude_faces_options{.mode = Extrude_mode::region, .distance = distance});
            const bool is_flat = (i != 1) && (i != 2);
            Drag       drag    = begin_drag(std::move(source), cases[i].second, Extrude_sharing::fan);
            ASSERT_EQ(drag.geometry->get_mesh().vertices.nb(), extruded.get_mesh().vertices.nb());
            for (const GEO::index_t vertex : drag.detached.moved_vertices) {
                set_pointf(drag.geometry->get_mesh().vertices, vertex, get_pointf(extruded.get_mesh().vertices, vertex));
            }
            drag.finish();
            SCOPED_TRACE("case " + std::to_string(i) + " distance " + std::to_string(distance));
            if (is_flat) {
                EXPECT_NONE(check_same_geometry(*drag.geometry, extruded));
                EXPECT_NONE(check_walls(drag));
            } else {
                // extrude_faces() also gives the facets that changed shape the texture of their new places: the rest is equal.
                const Shape a = to_shape(*drag.geometry);
                const Shape b = to_shape(extruded);
                EXPECT_EQ(a.facets, b.facets) << i;
                EXPECT_EQ(a.tags,   b.tags)   << i;
                for (const GEO::index_t corner : extruded.get_mesh().facet_corners) {
                    const GEO::vec3f normal = extruded.get_attributes().corner_normal.has(corner) ? extruded.get_attributes().corner_normal.get(corner) : GEO::vec3f{0.0f, 0.0f, 0.0f};
                    const GEO::vec3f other  = drag.geometry->get_attributes().corner_normal.has(corner) ? drag.geometry->get_attributes().corner_normal.get(corner) : GEO::vec3f{0.0f, 0.0f, 0.0f};
                    EXPECT_EQ(GEO::length(normal - other), 0.0f) << i << " corner " << corner;
                }
                for (const GEO::index_t edge : extruded.get_mesh().edges) {
                    const GEO::index_t v0 = extruded.get_mesh().edges.vertex(edge, 0);
                    const GEO::index_t v1 = extruded.get_mesh().edges.vertex(edge, 1);
                    EXPECT_EQ(drag.geometry->get_edge_sharpness(v0, v1), extruded.get_edge_sharpness(v0, v1)) << i << " edge " << v0 << ", " << v1;
                }
            }
        }
    }
}

// W2. Turned, scaled and lifted: the walls are skew quads. Each has the normal of its places, the colours of its edge,
// the tag, and a texture that goes on from the moved edge.
TEST(UnifyCases, W2_moved_vertices_turned_and_scaled)
{
    for (const double scale : {0.5, 1.0, 2.0}) {
        for (const double angle : {0.0, 0.5, 2.0}) {
            Drag         drag = begin_drag(box, facets_of(box, "top"));
            const double c    = std::cos(angle);
            const double s    = std::sin(angle);
            drag.move([&](const Vec3& p) {
                const Vec3 from_centre = p - Vec3{1.0, 1.0, 2.0};
                return Vec3{1.0, 1.0, 2.75} + (scale * Vec3{(c * from_centre.x) - (s * from_centre.y), (s * from_centre.x) + (c * from_centre.y), 0.0});
            });
            drag.finish();
            SCOPED_TRACE("scale " + std::to_string(scale) + " angle " + std::to_string(angle));
            EXPECT_EQ(drag.detached.walls.size(), 4u);
            EXPECT_NONE(check_walls(drag));
            EXPECT_NONE(check_closed(to_shape(*drag.geometry)));
        }
    }
}

// W2b. Tilted about a line through the middles of two of its edges: the walls of those edges cross themselves, their
// two halves face opposite ways, and their vector area is 0. They have no normal; the other two have theirs.
TEST(UnifyCases, W2b_walls_that_cross_themselves)
{
    Drag         drag = begin_drag(box, facets_of(box, "top"));
    const double c    = std::cos(0.4);
    const double s    = std::sin(0.4);
    drag.move([&](const Vec3& p) { return Vec3{p.x, 1.0 + (c * (p.y - 1.0)), 2.0 + (s * (p.y - 1.0))}; });
    drag.finish();
    EXPECT_NONE(check_walls(drag));
    std::size_t none_count = 0;
    for (const erhe::geometry::operation::Extrude_wall& wall : drag.detached.walls) {
        none_count += drag.geometry->get_attributes().corner_normal.has(drag.geometry->get_mesh().facets.corners_begin(wall.facet)) ? 0 : 1;
    }
    EXPECT_EQ(none_count, 2u);
}

// W3. Dragged sideways in the plane of the face: the walls along the drag have no area and no normal; the one behind
// is the floor that the face left, the one ahead the underside of what hangs over.
TEST(UnifyCases, W3_dragged_in_the_plane_of_the_face)
{
    Drag drag = begin_drag(box, facets_of(box, "top"));
    drag.move([](const Vec3& p) { return p + Vec3{0.5, 0.0, 0.0}; });
    drag.finish();
    EXPECT_NONE(check_walls(drag));
    std::size_t up_count   = 0;
    std::size_t down_count = 0;
    std::size_t none_count = 0;
    for (const erhe::geometry::operation::Extrude_wall& wall : drag.detached.walls) {
        const GEO::index_t first = drag.geometry->get_mesh().facets.corners_begin(wall.facet);
        if (!drag.geometry->get_attributes().corner_normal.has(first)) {
            ++none_count;
            continue;
        }
        const GEO::vec3f normal = drag.geometry->get_attributes().corner_normal.get(first);
        const bool       behind = position(*drag.geometry, drag.geometry->get_mesh().facet_corners.vertex(first)).x < 1.0;
        EXPECT_EQ(normal.z, behind ? 1.0f : -1.0f);
        up_count   += behind ? 1 : 0;
        down_count += behind ? 0 : 1;
    }
    EXPECT_EQ(up_count,   1u);
    EXPECT_EQ(down_count, 1u);
    EXPECT_EQ(none_count, 2u);

    // Along an edge that lies along no axis, where the places of a wall without area are on a line but for their
    // rounding, near the origin and far from it.
    for (const Vec3& offset : {Vec3{0.0, 0.0, 0.0}, Vec3{30.0, -20.0, 10.0}, Vec3{-700.0, 0.3, 90.0}}) {
        for (const double turn : {0.3, 1.1, 2.9}) {
            Shape hexagon = make_prism(turned(regular(6, 1.0), turn), 1.0, Caps::ngon);
            for (Vec3& point : hexagon.points) {
                point += offset;
            }
            for (const double amount : {0.37, 1.0, 3.3}) {
                SCOPED_TRACE("offset " + std::to_string(offset.x) + " turn " + std::to_string(turn) + " amount " + std::to_string(amount));
                Drag       slid  = begin_drag(hexagon, facets_of(hexagon, "top"));
                const Vec3 along = unit(hexagon.points[7] - hexagon.points[6]);
                slid.move([&](const Vec3& p) { return p + (amount * along); });
                slid.finish();
                std::size_t flat_count = 0;
                for (const erhe::geometry::operation::Extrude_wall& wall : slid.detached.walls) {
                    flat_count += slid.geometry->get_attributes().corner_normal.has(slid.geometry->get_mesh().facets.corners_begin(wall.facet)) ? 0 : 1;
                }
                EXPECT_EQ(flat_count, 2u); // the edge of the drag and the one across
            }
        }
    }
}

// W4. Dragged back to the start: every wall is without area. It has no normal, its corners have the texture of the
// edge, and nothing fails. (The tool commits nothing there; the library still leaves a mesh that can be drawn.)
TEST(UnifyCases, W4_dragged_back_to_the_start)
{
    Drag drag = begin_drag(box, facets_of(box, "top"));
    drag.move([](const Vec3& p) { return p + Vec3{0.3, 0.2, 0.7}; });
    drag.move([](const Vec3& p) { return p; });
    drag.finish();
    EXPECT_NONE(check_walls(drag));
    const erhe::geometry::Mesh_attributes& attributes = drag.geometry->get_attributes();
    for (const erhe::geometry::operation::Extrude_wall& wall : drag.detached.walls) {
        const GEO::index_t first = drag.geometry->get_mesh().facets.corners_begin(wall.facet);
        for (GEO::index_t i = 0; i < 4; ++i) {
            EXPECT_FALSE(attributes.corner_normal.has(first + i));
        }
        EXPECT_EQ(attributes.corner_texcoord_0.get(first).x,     attributes.corner_texcoord_0.get(first + 3).x);
        EXPECT_EQ(attributes.corner_texcoord_0.get(first + 1).y, attributes.corner_texcoord_0.get(first + 2).y);
    }
    EXPECT_EQ(volume(to_shape(*drag.geometry)), volume(box));
}

// W5. Edges at a boundary: the top of a box without its side s1. The wall at the open edge stands on the boundary.
TEST(UnifyCases, W5_edges_at_a_boundary)
{
    Shape open = box;
    open.facets.erase(open.facets.begin() + 1);
    open.tags  .erase(open.tags  .begin() + 1);
    std::unique_ptr<Geometry> source = to_geometry(open);
    add_corner_colors(*source);
    source->set_edge_sharpness(5, 6, 3.0f); // the open edge of the top
    Drag drag = begin_drag(std::move(source), facets_of(open, "top"));
    drag.move([](const Vec3& p) { return Vec3{p.x, p.y, p.z + 0.5}; });
    drag.finish();
    EXPECT_EQ(drag.detached.walls.size(), 4u);
    EXPECT_NONE(check_walls(drag));
    const GEO::index_t first = drag.source->get_mesh().facets.corners_begin(*drag.facets.begin());
    EXPECT_EQ(drag.geometry->get_edge_sharpness(5, 6), 3.0f);
    EXPECT_EQ(drag.geometry->get_edge_sharpness(drag.moved(first + 1), drag.moved(first + 2)), 3.0f);

    // A face with nothing around it: a sheet of one quad.
    Shape sheet;
    sheet.points = {{0, 0, 0}, {1, 0, 0}, {1, 1, 0}, {0, 1, 0}};
    sheet.add({0, 1, 2, 3}, "top");
    Drag lifted = begin_drag(sheet, facets_of(sheet, "top"));
    lifted.move([](const Vec3& p) { return p + Vec3{0.0, 0.0, 1.0}; });
    lifted.finish();
    EXPECT_EQ(lifted.detached.walls.size(), 4u);
    EXPECT_NONE(check_walls(lifted));
}

// W6. Two faces that touch in a point, which the tool moves as one vertex (Extrude_sharing::vertex): the edge from the
// point to its copy has four walls. All four are walls like the others.
TEST(UnifyCases, W6_faces_that_touch_in_a_point)
{
    const Shape     plate  = make_four_square_plate();
    const Facet_set facets = both(facets_of(plate, "q0"), facets_of(plate, "q2"));
    Drag            drag   = begin_drag(plate, facets);
    drag.move([](const Vec3& p) { return p + Vec3{0.1, 0.0, 0.5}; });
    drag.finish();
    EXPECT_EQ(drag.detached.walls.size(), 8u);
    EXPECT_NONE(check_walls(drag));
    GEO::index_t copy = GEO::NO_INDEX;
    for (std::size_t i = 0; i < drag.detached.origins.size(); ++i) {
        if (drag.detached.origins[i] == 16) {
            EXPECT_EQ(copy, GEO::NO_INDEX); // one copy
            copy = drag.detached.moved_vertices[i];
        }
    }
    ASSERT_NE(copy, GEO::NO_INDEX);
    const GEO::index_t edge = drag.geometry->get_edge(16, copy);
    ASSERT_NE(edge, GEO::NO_EDGE);
    EXPECT_EQ(drag.geometry->get_edge_facets(edge).size(), 4u);
}

// W7. A mesh without texture coordinates, colours and tags: the walls have a normal and nothing else, and the mesh
// gets no tags.
TEST(UnifyCases, W7_a_mesh_without_attributes)
{
    Shape bare = box;
    for (std::set<std::string>& tags : bare.tags) {
        tags.clear();
    }
    std::unique_ptr<Geometry> source = to_geometry(bare);
    source->get_attributes().corner_texcoord_0.clear();
    Drag drag = begin_drag(std::move(source), Facet_set{4});
    drag.move([](const Vec3& p) { return p + Vec3{0.0, 0.0, 0.5}; });
    drag.finish();
    EXPECT_FALSE(drag.geometry->has_facet_tags());
    const erhe::geometry::Mesh_attributes& attributes = drag.geometry->get_attributes();
    for (const erhe::geometry::operation::Extrude_wall& wall : drag.detached.walls) {
        const GEO::index_t first = drag.geometry->get_mesh().facets.corners_begin(wall.facet);
        EXPECT_TRUE (attributes.corner_normal    .has(first));
        EXPECT_FALSE(attributes.corner_texcoord_0.has(first));
        EXPECT_FALSE(attributes.corner_color_0   .has(first));
    }
}

// W8. The copy of a vertex has the attributes of its vertex from the start: colour, joints and weights, a stored normal.
TEST(UnifyCases, W8_vertex_attributes_of_the_copies)
{
    std::unique_ptr<Geometry> source = to_geometry(box);
    for (const GEO::index_t vertex : source->get_mesh().vertices) {
        source->get_attributes().vertex_color_0        .set(vertex, GEO::vec4f{0.1f * static_cast<float>(vertex), 0.0f, 0.0f, 1.0f});
        source->get_attributes().vertex_joint_indices_0.set(vertex, GEO::vec4u{vertex, 0u, 0u, 0u});
        source->get_attributes().vertex_joint_weights_0.set(vertex, GEO::vec4f{1.0f, 0.0f, 0.0f, 0.0f});
        source->get_attributes().vertex_normal         .set(vertex, GEO::vec3f{0.0f, 0.0f, 1.0f});
    }
    Drag drag = begin_drag(std::move(source), facets_of(box, "top"));
    ASSERT_EQ(drag.detached.moved_vertices.size(), 4u);
    const erhe::geometry::Mesh_attributes& attributes = drag.geometry->get_attributes();
    for (std::size_t i = 0; i < drag.detached.moved_vertices.size(); ++i) {
        const GEO::index_t copy   = drag.detached.moved_vertices[i];
        const GEO::index_t origin = drag.detached.origins[i];
        EXPECT_NE(copy, origin);
        ASSERT_TRUE(attributes.vertex_color_0.has(copy));
        EXPECT_EQ(attributes.vertex_color_0.get(copy).x, 0.1f * static_cast<float>(origin));
        ASSERT_TRUE(attributes.vertex_joint_indices_0.has(copy));
        EXPECT_EQ(attributes.vertex_joint_indices_0.get(copy).x, origin);
        EXPECT_TRUE(attributes.vertex_joint_weights_0.has(copy));
        EXPECT_TRUE(attributes.vertex_normal.has(copy));
        EXPECT_EQ(GEO::length(position(*drag.geometry, copy) - position(*drag.source, origin)), 0.0);
    }
}

// R3. A value that only some corners of a facet have is no value of a corner that takes of them all: the corner shows what
// the corners without it show. A corner that stands for one source corner keeps what that one has.
TEST(UnifyCases, R3_values_of_some_corners_are_not_blended)
{
    std::unique_ptr<Geometry> source = to_geometry(box);
    const Facet_set           top    = facets_of(box, "top");
    const GEO::index_t        first  = source->get_mesh().facets.corners_begin(*top.begin());
    source->get_attributes().corner_normal  .set(first, GEO::vec3f{1.0f, 0.0f, 0.0f});
    source->get_attributes().corner_color_0 .set(first, GEO::vec4f{1.0f, 0.0f, 0.0f, 1.0f});
    for (GEO::index_t i = 0; i < 4; ++i) {
        source->get_attributes().corner_color_1.set(first + i, GEO::vec4f{0.25f * static_cast<float>(i), 0.0f, 0.0f, 1.0f});
    }
    Geometry           result{"inset"};
    Inset_faces_result report;
    erhe::geometry::operation::inset_faces(*source, result, top, Inset_faces_options{.thickness = 0.25f}, &report);
    ASSERT_EQ(report.inset_facets.size(), 1u);
    ASSERT_EQ(report.rim_facets.size(), 4u);
    const erhe::geometry::Mesh_attributes& attributes = result.get_attributes();
    for (const GEO::index_t corner : result.get_mesh().facets.corners(report.inset_facets.front())) {
        EXPECT_FALSE(attributes.corner_normal .has(corner)) << corner;
        EXPECT_FALSE(attributes.corner_color_0.has(corner)) << corner;
        EXPECT_TRUE (attributes.corner_color_1.has(corner)) << corner; // all four have it
    }
    std::size_t kept = 0;
    for (const GEO::index_t rim : report.rim_facets) {
        for (const GEO::index_t corner : result.get_mesh().facets.corners(rim)) {
            if (attributes.corner_normal.has(corner)) {
                ++kept;
                EXPECT_EQ(attributes.corner_normal.get(corner).x, 1.0f);
                EXPECT_LT(GEO::length(position(result, result.get_mesh().facet_corners.vertex(corner)) - position(*source, source->get_mesh().facet_corners.vertex(first))), 1e-6);
            }
        }
    }
    EXPECT_EQ(kept, 2u); // the outer corner of the two rims at that vertex
}

// R4a. Where the weld at the limit leaves no sound mesh the inset stops just short of it, as extrude_faces() does: a
// quadrant of the top of a box subdivided twice, each facet by itself.
TEST(UnifyCases, R4a_inset_stops_short_of_an_unsound_weld)
{
    std::unique_ptr<Geometry> mesh = to_geometry(box);
    for (int i = 0; i < 2; ++i) {
        std::unique_ptr<Geometry> next  = std::make_unique<Geometry>("subdivided");
        const uint64_t            flags = erhe::geometry::operation::Geometry_operation::structural_post_process_flags;
        erhe::geometry::operation::catmull_clark_subdivision(*mesh, *next, nullptr, nullptr, flags, flags);
        mesh = std::move(next);
    }
    const Shape source = to_shape(*mesh);
    Facet_set   quadrant;
    for (std::size_t f = 0; f < source.facets.size(); ++f) {
        Vec3 centre{0.0, 0.0, 0.0};
        for (const int point : source.facets[f]) {
            centre += source.points[point] / static_cast<double>(source.facets[f].size());
        }
        if ((centre.z > 1.4) && (centre.x > 1.0)) {
            quadrant.insert(static_cast<GEO::index_t>(f));
        }
    }
    ASSERT_GE(quadrant.size(), 8u);
    const Inset_run committed = inset(source, quadrant, {.individual = true}, 0.5, Inset_overlap::clamp);
    EXPECT_NONE(check_closed(committed.result));
    EXPECT_NONE(check_facets(committed.result, Planarity::not_required));
    EXPECT_LT(committed.report.thickness_used, committed.report.thickness_limit);
    EXPECT_FLOAT_EQ(committed.report.thickness_used, 0.999f * committed.report.thickness_limit);
    // It is the mesh of that thickness asked for.
    const Inset_run asked = inset(source, quadrant, {.individual = true}, committed.report.thickness_used, Inset_overlap::clamp);
    EXPECT_NONE(check_same_geometry(*asked.geometry, *committed.geometry));
    EXPECT_EQ(committed.selection.facets, asked.selection.facets);
}

// R4b. Two opposite uprights of a box bevelled until they use up their faces: the weld would leave one quad.
TEST(UnifyCases, R4b_bevel_stops_short_of_an_unsound_weld)
{
    const Edge_set  edges{{0, 4}, {2, 6}};
    const Bevel_run committed = bevel(box, edges, 5.0, Bevel_overlap::clamp);
    EXPECT_NONE(check_closed(committed.result));
    EXPECT_NONE(check_facets(committed.result));
    EXPECT_NEAR(committed.report.amount_limit, 2.0f, 1e-5f);
    EXPECT_FLOAT_EQ(committed.report.amount_used, 0.999f * committed.report.amount_limit);
    EXPECT_FALSE(committed.selection.facets.empty());
    // A weld that leaves a sound mesh stays: all twelve edges of the box meet in an octahedron.
    Edge_set all;
    for (int i = 0; i < 4; ++i) {
        all.insert({std::min(i, (i + 1) % 4), std::max(i, (i + 1) % 4)});
        all.insert({std::min(4 + i, 4 + ((i + 1) % 4)), std::max(4 + i, 4 + ((i + 1) % 4))});
        all.insert({i, i + 4});
    }
    const Bevel_run octahedron = bevel(box, all, 5.0, Bevel_overlap::clamp);
    EXPECT_EQ(octahedron.report.amount_used, octahedron.report.amount_limit);
    EXPECT_EQ(octahedron.result.points.size(), 6u);
    EXPECT_EQ(octahedron.result.facets.size(), 8u);
    EXPECT_NONE(check_closed(octahedron.result));
}
