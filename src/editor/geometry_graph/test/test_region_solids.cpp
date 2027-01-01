#include "geometry_graph/test/group_instance.hpp"

#include "geometry_graph/geometry_graph.hpp"
#include "geometry_graph/geometry_graph_node.hpp"
#include "geometry_graph/geometry_graph_node_factory.hpp"
#include "level/kit_mesh_builder.hpp"
#include "level/kit_part_list.hpp"
#include "level/kit_region_blocks.hpp"
#include "level/kit_shape_checks.hpp"

#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/mesh_report.hpp"
#include "erhe_geometry/region_2d.hpp"
#include "erhe_graph/pin.hpp"
#include "erhe_sdf/sdf_function.hpp"

#include <geogram/mesh/mesh.h>
#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>
#include <memory>
#include <numbers>
#include <random>
#include <string>
#include <string_view>
#include <thread>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

// Solids and functions made of regions (doc/editor/geometry_nodes.md "Solids from regions").
namespace {

using editor::Geometry_graph_node;
using editor::test::Mesh_content;
using erhe::geometry::Geometry;
using erhe::geometry::Mesh_report;
using erhe::geometry::Region_2d;
using erhe::geometry::Region_loop;
using json = nlohmann::json;

constexpr double c_pi = std::numbers::pi;

class Solid_graph
{
public:
    ~Solid_graph() noexcept
    {
        for (const std::shared_ptr<Geometry_graph_node>& node : m_nodes) {
            m_graph.unregister_node(node.get());
        }
    }

    auto add(const std::string& type, const json& parameters = json::object(), const std::vector<std::pair<const char*, Geometry_graph_node*>>& links = {}) -> Geometry_graph_node&
    {
        const std::shared_ptr<Geometry_graph_node> node = editor::make_geometry_graph_node(editor::test::get_empty_context(), type);
        EXPECT_EQ(node->refuse_parameters(parameters), "") << type;
        node->read_parameters(parameters);
        m_nodes.push_back(node);
        m_graph.register_node(node.get());
        for (const auto& [pin_name, source] : links) {
            const auto pin = std::ranges::find_if(node->get_input_pins(), [name = std::string_view{pin_name}](const erhe::graph::Pin& input) { return input.get_name() == name; });
            EXPECT_NE(pin, node->get_input_pins().end()) << type << " " << pin_name;
            EXPECT_NE(m_graph.connect(&source->get_output_pins().at(0), &*pin), nullptr) << type << " " << pin_name;
        }
        return *node;
    }
    // A region of closed outlines, in which an odd number of them is around the inside.
    auto add_region(const std::vector<std::vector<glm::vec2>>& outlines) -> Geometry_graph_node&
    {
        Geometry_graph_node* sum = nullptr;
        for (const std::vector<glm::vec2>& outline : outlines) {
            json rows = json::array();
            for (const glm::vec2& point : outline) {
                rows.push_back({point.x, point.y});
            }
            Geometry_graph_node& region = add("region_from_profile", json::object(), {{"profile", &add("profile", {{"rows", rows}})}});
            sum = (sum == nullptr) ? &region : &add("region_boolean", {{"operation", "xor"}}, {{"a", sum}, {"b", &region}});
        }
        return *sum;
    }
    auto get_region(Geometry_graph_node& node) -> std::shared_ptr<const Region_2d>
    {
        m_graph.evaluate();
        EXPECT_TRUE(node.get_output(0).get_region());
        return node.get_output(0).get_region();
    }
    // The mesh of a part that has no warning.
    auto get_mesh(Geometry_graph_node& part) -> std::shared_ptr<Geometry>
    {
        Geometry_graph_node& mesh = add("part_to_geometry", json::object(), {{"part", &part}});
        m_graph.evaluate();
        EXPECT_EQ(part.get_warnings(), std::vector<std::string>{});
        EXPECT_TRUE(mesh.get_output(0).get_geometry());
        return mesh.get_output(0).get_geometry();
    }
    auto get_refusal(Geometry_graph_node& node) -> std::string
    {
        m_graph.evaluate();
        const std::vector<std::string> warnings = node.get_warnings();
        EXPECT_EQ(warnings.size(), 1u) << node.get_name();
        return warnings.empty() ? std::string{} : warnings.back();
    }
    void evaluate() { m_graph.evaluate(); }

private:
    editor::Geometry_graph                            m_graph;
    std::vector<std::shared_ptr<Geometry_graph_node>> m_nodes;
};

[[nodiscard]] auto get_report(const Geometry& geometry) -> Mesh_report
{
    erhe::geometry::Mesh_report_scratch scratch;
    Mesh_report                         report;
    erhe::geometry::compute_mesh_report(geometry, scratch, report);
    return report;
}

// Closed, of this genus and volume, without a facet the kit refuses.
void expect_solid(const Geometry& geometry, const int genus, const std::size_t component_count, const double volume)
{
    const Mesh_report report = get_report(geometry);
    EXPECT_TRUE(report.closed) << report.boundary_edge_count << " " << report.non_manifold_edge_count << " " << report.inconsistent_edge_count;
    EXPECT_EQ(report.genus.value_or(-1), genus);
    EXPECT_EQ(report.components.size(), component_count);
    EXPECT_EQ(report.facet_without_area_count, 0u);
    EXPECT_NEAR(report.volume.value_or(0.0), volume, 2.0e-6 * std::max(1.0, volume));
}

void expect_kit_mesh(const Geometry& geometry)
{
    const editor::Kit_mesh_report report = editor::check_kit_mesh(geometry.get_mesh());
    EXPECT_TRUE(report.is_valid()) << (report.problems.empty() ? std::string{} : report.problems.front());
    const editor::Kit_texcoord_report texcoords = editor::check_kit_texcoords(geometry.get_mesh(), 50.0f);
    EXPECT_EQ(texcoords.missing + texcoords.zero_area + texcoords.mirrored + texcoords.extreme_stretch, 0u) << (texcoords.problems.empty() ? std::string{} : texcoords.problems.front());
}

// A rounded plate with a round hole and a slot.
auto add_plate(Solid_graph& graph) -> Geometry_graph_node&
{
    Geometry_graph_node& plate = graph.add("region_rectangle", {{"size_x", 2.0f}, {"size_y", 1.5f}, {"corner_radius", 0.25f}, {"edge_name", "rim"}});
    Geometry_graph_node& bore  = graph.add("region_circle",    {{"radius", 0.25f}, {"edge_name", "bore"}});
    Geometry_graph_node& slot  = graph.add("region_transform", {{"x", 0.7f}, {"rotation", 90.0f}}, {{"region", &graph.add("region_slot", {{"length", 0.75f}, {"width", 0.2f}, {"edge_name", "slot"}})}});
    Geometry_graph_node& cut   = graph.add("region_boolean",   {{"operation", "difference"}}, {{"a", &plate}, {"b", &bore}, {"b", &slot}});
    return cut;
}

template <typename T>
[[nodiscard]] auto get_block(const Geometry_graph_node& node) -> const T*
{
    const std::shared_ptr<const editor::Kit_part_list> parts = node.get_output(0).get_part();
    const editor::Kit_part_list::Part* const           part  = parts ? std::get_if<editor::Kit_part_list::Part>(&parts->get_content()) : nullptr;
    return (part != nullptr) ? dynamic_cast<const T*>(part->block.get()) : nullptr;
}

[[nodiscard]] auto make_region(const std::vector<std::vector<glm::dvec2>>& outlines) -> std::shared_ptr<const Region_2d>
{
    std::vector<erhe::geometry::Region_polyline> curves;
    for (const std::vector<glm::dvec2>& outline : outlines) {
        curves.emplace_back().points = outline;
    }
    const std::shared_ptr<Region_2d> region = std::make_shared<Region_2d>();
    EXPECT_EQ(erhe::geometry::region_from_polylines(curves, erhe::geometry::Region_fill_rule::even_odd, *region), erhe::geometry::Region_status::ok);
    return region;
}

[[nodiscard]] auto make_block_geometry(const std::shared_ptr<const editor::Kit_part_block>& block) -> std::shared_ptr<Geometry>
{
    return editor::make_part_geometry(*editor::make_kit_part(block, editor::Kit_frame{}, 0), 50.0f);
}

const std::vector<glm::vec2> c_square {{0.0f, 0.0f}, {4.0f, 0.0f}, {4.0f, 4.0f}, {0.0f, 4.0f}};
const std::vector<glm::vec2> c_diamond{{2.0f, 0.0f}, {3.0f, 1.0f}, {2.0f, 2.0f}, {1.0f, 1.0f}}; // touches the square

} // anonymous namespace

TEST(Region_solids, a_plate_with_holes_is_closed_on_every_axis)
{
    Solid_graph          graph;
    Geometry_graph_node& plate = add_plate(graph);
    const double         area  = erhe::geometry::region_area(*graph.get_region(plate));
    for (const char* const axis : {"x", "y", "z"}) {
        for (const auto& [front, back] : {std::pair{0.3f, -0.1f}, std::pair{-0.1f, 0.3f}}) {
            for (const char* const map : {"around", "along"}) {
                Geometry_graph_node&            solid    = graph.add("extrude_region", {{"axis", axis}, {"front", front}, {"back", back}, {"map", map}}, {{"region", &plate}});
                const std::shared_ptr<Geometry> geometry = graph.get_mesh(solid);
                expect_solid(*geometry, 2, 1, area * 0.4);
                expect_kit_mesh(*geometry);
            }
        }
    }
}

TEST(Region_solids, islands_are_bodies_of_their_own)
{
    Solid_graph          graph;
    Geometry_graph_node& target = graph.add_region({c_square, {{1.0f, 1.0f}, {3.0f, 1.0f}, {3.0f, 3.0f}, {1.0f, 3.0f}}, {{1.5f, 1.5f}, {2.5f, 1.5f}, {2.5f, 2.5f}, {1.5f, 2.5f}}, {{1.75f, 1.75f}, {2.25f, 1.75f}, {2.25f, 2.25f}, {1.75f, 2.25f}}});
    expect_solid(*graph.get_mesh(graph.add("extrude_region", json::object(), {{"region", &target}})), 2, 2, 12.0 + 0.75);
}

// Each corner of the inside has vertices of its own, so that what touches in a point is no non-manifold edge.
TEST(Region_solids, loops_that_touch_stay_manifold)
{
    Solid_graph          graph;
    Geometry_graph_node& bitten  = graph.add_region({c_square, c_diamond});
    Geometry_graph_node& squares = graph.add_region({{{0.0f, 0.0f}, {1.0f, 0.0f}, {1.0f, 1.0f}, {0.0f, 1.0f}}, {{1.0f, 1.0f}, {2.0f, 1.0f}, {2.0f, 2.0f}, {1.0f, 2.0f}}});
    Geometry_graph_node& holes   = graph.add("region_boolean", {{"operation", "difference"}}, {{"a", &graph.add_region({{{-1.0f, -1.0f}, {3.0f, -1.0f}, {3.0f, 3.0f}, {-1.0f, 3.0f}}})}, {"b", &squares}});
    Geometry_graph_node& bitten_solid = graph.add("extrude_region", json::object(), {{"region", &bitten}});
    EXPECT_EQ(graph.get_region(bitten)->get_loops().size(), 2u);
    expect_solid(*graph.get_mesh(bitten_solid), 0, 1, 14.0); // the hole opens into the side: no tunnel is left
    expect_solid(*graph.get_mesh(graph.add("extrude_region", json::object(), {{"region", &squares}})), 0, 2, 2.0);
    expect_solid(*graph.get_mesh(graph.add("extrude_region", json::object(), {{"region", &holes}})),   1, 1, 14.0); // one tunnel of two holes
    ASSERT_NE(get_block<editor::Kit_region_extrusion_part>(bitten_solid), nullptr);
    EXPECT_EQ(get_block<editor::Kit_region_extrusion_part>(bitten_solid)->get_section().loops.size(), 1u);

    Geometry_graph_node&            tapered  = graph.add("extrude_region", {{"taper", 0.1f}}, {{"region", &bitten}});
    const std::shared_ptr<Geometry> geometry = graph.get_mesh(tapered);
    EXPECT_TRUE(get_report(*geometry).closed); // the front comes apart where the back touches
    EXPECT_EQ(get_report(*geometry).genus.value_or(-1), 0);
}

// Curves that cross themselves and each other, with holes, islands and thin parts.
TEST(Region_solids, random_regions_are_closed)
{
    std::mt19937 random{11};
    const auto   draw     = [&random]() { return (static_cast<double>(random() % 20001u) / 1000.0) - 10.0; };
    int          made     = 0;
    int          tapered  = 0;
    for (int round = 0; round < 60; ++round) {
        std::vector<erhe::geometry::Region_polyline> curves(2);
        for (erhe::geometry::Region_polyline& curve : curves) {
            for (int i = 0; i < (4 + (round % 12)); ++i) {
                curve.points.emplace_back(draw(), draw());
            }
        }
        const std::shared_ptr<Region_2d> region = std::make_shared<Region_2d>();
        ASSERT_EQ(erhe::geometry::region_from_polylines(curves, erhe::geometry::Region_fill_rule::even_odd, *region), erhe::geometry::Region_status::ok);
        for (const float taper : {0.0f, 0.001f, -0.001f}) {
            std::shared_ptr<const editor::Kit_region_extrusion_part> part;
            const std::string refusal = editor::make_kit_region_extrusion(region, {.axis = (round % 2 == 0) ? editor::Kit_axis::z : editor::Kit_axis::y, .front = 1.0f, .back = 0.0f, .taper = taper}, part);
            if (!refusal.empty()) {
                EXPECT_TRUE((taper != 0.0f) || (refusal.find("Region Simplify") != std::string::npos)) << refusal;
                continue;
            }
            const std::shared_ptr<Geometry> geometry = editor::make_part_geometry(*editor::make_kit_part(part, editor::Kit_frame{}, 0), 50.0f);
            const Mesh_report               report   = get_report(*geometry);
            EXPECT_TRUE(report.closed) << round << " " << taper;
            EXPECT_NEAR(report.volume.value_or(0.0), erhe::geometry::region_area(*region), (taper == 0.0f) ? 1.0e-3 : 0.5) << round;
            ++((taper == 0.0f) ? made : tapered);
        }
    }
    EXPECT_GT(made, 50);
    EXPECT_GT(tapered, 50);
}

TEST(Region_solids, one_outline_gives_the_mesh_of_an_extrusion)
{
    for (const auto& [axis, front, back, rows] : {
        std::tuple{"z",  0.5f, -0.25f, json{{-1.0f, -0.5f}, {1.0f, -0.5f}, {1.0f, 0.5f}, {-1.0f, 0.5f}}},
        std::tuple{"z", -0.25f, 0.5f,  json{{-1.0f, -0.5f}, {-1.0f, 0.5f}, {1.0f, 0.5f}, {1.0f, -0.5f}}},
        std::tuple{"y",  0.5f, -0.25f, json{{-1.0f, -0.5f}, {-1.0f, 0.5f}, {1.0f, 0.5f}, {1.0f, -0.5f}}},
        std::tuple{"x",  0.5f, -0.25f, json{{-1.0f, -0.5f}, {-1.0f, 0.5f}, {1.0f, 0.5f}, {1.0f, -0.5f}}}
    }) {
        Solid_graph          graph;
        const json           parameters{{"axis", axis}, {"front", front}, {"back", back}, {"front_slot", 2}, {"slot", 1}};
        Geometry_graph_node& frame     = graph.add("frame", {{"form", 1}, {"origin", {0.25f, 0.5f, -0.75f}}, {"direction", {0.6f, 0.0f, 0.8f}}});
        Geometry_graph_node& region    = graph.add("region_rectangle", {{"size_x", 2.0f}});
        Geometry_graph_node& profile   = graph.add("profile", {{"rows", rows}});
        Geometry_graph_node& expected  = graph.add("extrusion",      parameters, {{"frame", &frame}, {"outline", &profile}});
        Geometry_graph_node& by_region = graph.add("extrusion",      parameters, {{"frame", &frame}, {"region", &region}});
        Geometry_graph_node& extruded  = graph.add("extrude_region", parameters, {{"frame", &frame}, {"region", &region}});
        const Mesh_content   content   = editor::test::get_mesh_content(*graph.get_mesh(expected));
        EXPECT_EQ(editor::test::get_mesh_content(*graph.get_mesh(by_region)), content) << axis;
        EXPECT_EQ(editor::test::get_mesh_content(*graph.get_mesh(extruded)),  content) << axis;
    }
}

TEST(Region_solids, a_taper_has_the_volume_between_its_ends)
{
    Solid_graph          graph;
    Geometry_graph_node& plate   = add_plate(graph);
    Geometry_graph_node& middle  = graph.add("region_offset", {{"delta", -0.02f}}, {{"region", &plate}});
    Geometry_graph_node& end     = graph.add("region_offset", {{"delta", -0.04f}}, {{"region", &plate}});
    const double         wide    = erhe::geometry::region_area(*graph.get_region(plate));
    const double         narrow  = erhe::geometry::region_area(*graph.get_region(end));
    const double         volume  = 0.5 * (wide + (4.0 * erhe::geometry::region_area(*graph.get_region(middle))) + narrow) / 6.0;
    for (const char* const axis : {"y", "z"}) {
        for (const float taper : {0.04f, -0.04f}) {
            Geometry_graph_node&            solid    = graph.add("extrude_region", {{"axis", axis}, {"front", 0.5f}, {"back", 0.0f}, {"taper", taper}}, {{"region", &plate}});
            const std::shared_ptr<Geometry> geometry = graph.get_mesh(solid);
            const Mesh_report               report   = get_report(*geometry);
            EXPECT_TRUE(report.closed);
            EXPECT_EQ(report.genus.value_or(-1), 2);
            EXPECT_NEAR(report.volume.value_or(0.0), volume, 1.0e-5);
            expect_kit_mesh(*geometry);
            double area_at_front = 0.0; // of the facets there
            for (const GEO::index_t facet : geometry->get_mesh().facets) {
                const GEO::vec3f a = erhe::geometry::get_pointf(geometry->get_mesh().vertices, geometry->get_mesh().facets.vertex(facet, 0));
                for (GEO::index_t i = 1; (i + 1) < geometry->get_mesh().facets.nb_vertices(facet); ++i) {
                    const GEO::vec3f b = erhe::geometry::get_pointf(geometry->get_mesh().vertices, geometry->get_mesh().facets.vertex(facet, i));
                    const GEO::vec3f c = erhe::geometry::get_pointf(geometry->get_mesh().vertices, geometry->get_mesh().facets.vertex(facet, i + 1));
                    const bool       is_y = axis[0] == 'y';
                    if ((is_y ? (a.y + b.y + c.y) : (a.z + b.z + c.z)) == 1.5f) {
                        area_at_front += 0.5 * static_cast<double>(GEO::length(GEO::cross(b - a, c - a)));
                    }
                }
            }
            EXPECT_NEAR(area_at_front, (taper > 0.0f) ? narrow : wide, 1.0e-5);
        }
    }
}

TEST(Region_solids, a_taper_that_loses_an_edge_names_one_that_works)
{
    Solid_graph          graph;
    Geometry_graph_node& notched = graph.add_region({{{0.0f, 0.0f}, {2.0f, 0.0f}, {2.0f, 1.0f}, {1.1f, 1.0f}, {1.1f, 1.1f}, {0.0f, 1.1f}}});
    Geometry_graph_node& solid   = graph.add("extrude_region", {{"taper", 0.75f}}, {{"region", &notched}});
    const std::string    refusal = graph.get_refusal(solid);
    const std::string    text    = "No output: The taper of 0.75 m joins, cuts or removes edges of the region, and both ends need the same ones; ";
    const std::size_t    begin   = refusal.find("ones; ");
    ASSERT_NE(begin, std::string::npos) << refusal;
    EXPECT_NE(refusal.find(text.substr(11)), std::string::npos) << refusal;
    const float working = std::stof(refusal.substr(begin + 6));
    EXPECT_GT(working, 0.3f);
    EXPECT_LT(working, 0.6f);
    solid.read_parameters({{"taper", working}});
    EXPECT_TRUE(get_report(*graph.get_mesh(solid)).closed);

    // Two holes that grow into each other, and a region that is gone.
    Geometry_graph_node& holes = graph.add_region({c_square, {{1.0f, 1.0f}, {1.9f, 1.0f}, {1.9f, 2.0f}, {1.0f, 2.0f}}, {{2.1f, 1.0f}, {3.0f, 1.0f}, {3.0f, 2.0f}, {2.1f, 2.0f}}});
    EXPECT_NE(graph.get_refusal(graph.add("extrude_region", {{"taper", -0.2f}}, {{"region", &holes}})).find("m works"), std::string::npos);
    EXPECT_NE(graph.get_refusal(graph.add("extrude_region", {{"taper", 3.0f}},  {{"region", &holes}})).find("m works"), std::string::npos);
}

TEST(Region_solids, open_ends_and_slots)
{
    Solid_graph                     graph;
    Geometry_graph_node&            plate    = add_plate(graph);
    Geometry_graph_node&            solid    = graph.add("extrude_region", {{"slot", 1}, {"front_slot", 2}, {"back_slot", 3}, {"hole_slot", 4}}, {{"region", &plate}});
    const std::shared_ptr<Geometry> geometry = graph.get_mesh(solid);
    const std::size_t               points   = graph.get_region(plate)->get_points().size();
    const std::size_t               rim      = graph.get_region(plate)->get_loops()[0].point_count;
    std::vector<uint32_t>           slots;
    editor::read_kit_facet_slots(geometry->get_mesh(), slots);
    EXPECT_EQ(solid.get_output(0).get_part()->get_slot_count(), 5u);
    EXPECT_EQ(std::ranges::count(slots, 1u), static_cast<std::ptrdiff_t>(rim));
    EXPECT_EQ(std::ranges::count(slots, 4u), static_cast<std::ptrdiff_t>(points - rim));
    EXPECT_EQ(std::ranges::count(slots, 2u), std::ranges::count(slots, 3u));
    EXPECT_GT(std::ranges::count(slots, 2u), 0);

    const std::size_t flat = static_cast<std::size_t>(std::ranges::count(slots, 2u));
    for (const char* const end : {"front_end", "back_end"}) {
        Geometry_graph_node& open   = graph.add("extrude_region", {{end, "open"}}, {{"region", &plate}});
        const Mesh_report    report = get_report(*graph.get_mesh(open));
        EXPECT_FALSE(report.closed);
        EXPECT_EQ(report.boundary_edge_count, points);
        EXPECT_EQ(report.facet_count, points + flat);
    }
}

// A hole that touches its outer is one outline with it, and its sides have the hole slot all the same.
TEST(Region_solids, a_hole_that_touches_has_its_slot)
{
    Solid_graph           graph;
    Geometry_graph_node&  bitten = graph.add_region({c_square, c_diamond});
    Geometry_graph_node&  solid  = graph.add("extrude_region", {{"slot", 1}, {"front_slot", 2}, {"back_slot", 3}, {"hole_slot", 4}}, {{"region", &bitten}});
    std::vector<uint32_t> slots;
    const std::shared_ptr<Geometry> geometry = graph.get_mesh(solid);
    const GEO::Mesh&                mesh     = geometry->get_mesh();
    editor::read_kit_facet_slots(mesh, slots);
    EXPECT_EQ(std::ranges::count(slots, 4u), 4);
    EXPECT_EQ(std::ranges::count(slots, 1u), static_cast<std::ptrdiff_t>(graph.get_region(bitten)->get_points().size()) - 4);
    for (const GEO::index_t facet : mesh.facets) {
        if (slots[facet] != 4u) {
            continue;
        }
        for (const GEO::index_t corner : mesh.facets.corners(facet)) {
            const GEO::vec3f p = erhe::geometry::get_pointf(mesh.vertices, mesh.facet_corners.vertex(corner));
            EXPECT_FLOAT_EQ(std::abs(p.x - 2.0f) + std::abs(p.y - 1.0f), 1.0f); // on the diamond
        }
    }
}

// Far from the origin float has no room for these places, though the outline has no two points that are one.
TEST(Region_solids, a_place_too_thin_for_float_is_told)
{
    const auto make_wall = [](const double at) {
        return make_region({{{at, at}, {at + 1.0, at}, {at + 1.0, at + 1.0}, {at, at + 1.0}}, {{at + 0.00003, at + 0.1}, {at + 0.9, at + 0.1}, {at + 0.9, at + 0.9}, {at + 0.00003, at + 0.9}}});
    };
    const auto make_neck = [](const double at, const double width) {
        const double low  = at + 0.5;
        const double high = low + width;
        return make_region({{
            {at, at}, {at + 1.0, at}, {at + 1.0, low}, {at + 2.0, low}, {at + 2.0, at}, {at + 3.0, at},
            {at + 3.0, at + 1.0}, {at + 2.0, at + 1.0}, {at + 2.0, high}, {at + 1.0, high}, {at + 1.0, at + 1.0}, {at, at + 1.0}
        }});
    };
    std::shared_ptr<const editor::Kit_region_extrusion_part> part;
    for (const std::shared_ptr<const Region_2d>& region : {make_wall(1000.0), make_neck(1000.0, 0.00003)}) {
        for (const auto& [front, back] : {std::pair{1.0f, 0.0f}, std::pair{0.0f, 1.0f}}) {
            const std::string refusal = editor::make_kit_region_extrusion(region, {.front = front, .back = back}, part);
            EXPECT_NE(refusal.find(" m thin at (100"), std::string::npos) << refusal;
            EXPECT_FALSE(part);
        }
    }
    for (const std::shared_ptr<const Region_2d>& region : {make_wall(0.0), make_neck(0.0, 0.00003)}) {
        ASSERT_EQ(editor::make_kit_region_extrusion(region, {.front = 1.0f, .back = 0.0f}, part), "");
        EXPECT_EQ(get_report(*make_block_geometry(part)).facet_without_area_count, 0u);
    }

    // The narrow end alone.
    part.reset();
    const std::shared_ptr<const Region_2d> neck    = make_neck(100.0, 0.2);
    const std::string                      refusal = editor::make_kit_region_extrusion(neck, {.front = 1.0f, .back = 0.0f, .taper = 0.09999f}, part);
    EXPECT_NE(refusal.find("At the narrow end of the taper of 0.09999 m: The region is about "), std::string::npos) << refusal;
    EXPECT_NE(refusal.find("; 0.09"), std::string::npos) << refusal;
    EXPECT_FALSE(part);

    // The ends of a sweep are where its path is.
    for (const float end : {1.0f, 1000.0f}) {
        editor::Kit_sweep_shape shape;
        for (const float x : {0.0f, end}) {
            shape.stations.push_back({.center = glm::vec3{x, 0.0f, x}, .side = glm::vec3{1.0f, 0.0f, 0.0f}, .up = glm::vec3{0.0f, 1.0f, 0.0f}});
        }
        ASSERT_EQ(editor::make_kit_sweep_region(make_wall(0.0), shape), "");
        const std::string sweep_refusal = editor::check_kit_sweep(shape, nullptr);
        EXPECT_EQ(sweep_refusal.find(" m thin at (") != std::string::npos, end > 1.0f) << sweep_refusal;
        EXPECT_EQ(sweep_refusal.empty(), end == 1.0f) << sweep_refusal;
    }
}

// The corner at 0.02 is farther from flat than the least turn, but by less than float tells at 30 m.
TEST(Region_solids, a_flat_corner_stays_convex_in_float)
{
    for (const double at : {0.0, 30.0}) {
        const std::shared_ptr<const Region_2d> region = make_region({{{at, at}, {at + 0.02, at - 0.00001}, {at + 2.0, at}, {at + 2.0, at + 1.0}, {at, at + 1.0}}});
        std::shared_ptr<const editor::Kit_region_extrusion_part> part;
        ASSERT_EQ(editor::make_kit_region_extrusion(region, {.front = 1.0f, .back = 0.0f}, part), "");
        EXPECT_EQ(part->get_section().pieces.size(), (at == 0.0) ? 1u : 2u);
        expect_kit_mesh(*make_block_geometry(part));
    }
}

TEST(Region_solids, curves_shade_round_and_corners_hard)
{
    Solid_graph                     graph;
    Geometry_graph_node&            plate    = graph.add("region_rectangle", {{"size_x", 2.0f}, {"size_y", 2.0f}});
    Geometry_graph_node&            cut      = graph.add("region_boolean", {{"operation", "difference"}}, {{"a", &plate}, {"b", &graph.add("region_circle", {{"radius", 0.25f}})}});
    const std::shared_ptr<Geometry> geometry = graph.get_mesh(graph.add("extrude_region", json::object(), {{"region", &cut}}));
    const GEO::Mesh&                mesh     = geometry->get_mesh();
    int                             round    = 0;
    int                             flat     = 0;
    for (const GEO::index_t facet : mesh.facets) {
        for (const GEO::index_t corner : mesh.facets.corners(facet)) {
            const GEO::vec3f p = erhe::geometry::get_pointf(mesh.vertices, mesh.facet_corners.vertex(corner));
            const GEO::vec3f n = geometry->get_attributes().corner_normal.get(corner);
            if (std::abs(n.z) > 0.5f) {
                EXPECT_GT(std::abs(n.z), 0.999999f); // the ends are flat up to the rims
                ++flat;
            } else if (std::hypot(p.x, p.y) < 0.5f) {
                EXPECT_GT(-((n.x * p.x) + (n.y * p.y)) / 0.25f, 0.9999f); // toward the axis of the hole
                ++round;
            } else {
                EXPECT_GT(std::max(std::abs(n.x), std::abs(n.y)), 0.999999f);
            }
        }
    }
    EXPECT_GT(round, 100);
    EXPECT_GT(flat, 100);
}

TEST(Region_solids, a_side_knows_the_name_of_its_edge)
{
    Solid_graph          graph;
    Geometry_graph_node& plate = add_plate(graph);
    for (const char* const axis : {"y", "z"}) { // reversed and as the region
        Geometry_graph_node&                           solid    = graph.add("extrude_region", {{"axis", axis}}, {{"region", &plate}});
        const std::shared_ptr<Geometry>                geometry = graph.get_mesh(solid);
        const editor::Kit_region_extrusion_part* const block    = get_block<editor::Kit_region_extrusion_part>(solid);
        ASSERT_NE(block, nullptr);
        const editor::Kit_region_section& section = block->get_section();
        int                               counts[3]{};
        for (GEO::index_t facet = 0; facet < section.edges.size(); ++facet) { // the sides come first, in the order of the section
            const std::string_view name   = section.region->get_edge_name(section.edges[facet]);
            glm::vec2              middle{0.0f};
            for (GEO::index_t i = 0; i < 4; ++i) {
                const GEO::vec3f p = erhe::geometry::get_pointf(geometry->get_mesh().vertices, geometry->get_mesh().facets.vertex(facet, i));
                middle += 0.25f * glm::vec2{p.x, (axis[0] == 'y') ? p.z : p.y};
            }
            const bool is_bore = glm::length(middle) < 0.3f;
            const bool is_slot = !is_bore && (std::abs(middle.x - 0.7f) < 0.15f) && (std::abs(middle.y) < 0.4f);
            EXPECT_EQ(name, is_bore ? "bore" : (is_slot ? "slot" : "rim")) << middle.x << " " << middle.y;
            ++counts[is_bore ? 0 : (is_slot ? 1 : 2)];
        }
        EXPECT_GT(counts[0], 8);
        EXPECT_GT(counts[1], 8);
        EXPECT_GT(counts[2], 8);
    }
}

TEST(Region_solids, an_extrusion_takes_a_region_in_place_of_pieces)
{
    Solid_graph          graph;
    Geometry_graph_node& plate    = add_plate(graph);
    Geometry_graph_node& solid    = graph.add("extrusion",      {{"front", 0.25f}, {"back", 0.0f}}, {{"region", &plate}});
    Geometry_graph_node& expected = graph.add("extrude_region", {{"front", 0.25f}, {"back", 0.0f}}, {{"region", &plate}});
    const Mesh_content   content  = editor::test::get_mesh_content(*graph.get_mesh(expected));
    EXPECT_EQ(editor::test::get_mesh_content(*graph.get_mesh(solid)), content);

    solid.read_parameters({{"pieces", {{0, 1, 2}}}});
    EXPECT_EQ(graph.get_refusal(solid), "The pieces are not used: the region gives its own"); // a note, with the part
    Geometry_graph_node& mesh = graph.add("part_to_geometry", json::object(), {{"part", &solid}});
    graph.evaluate();
    ASSERT_TRUE(mesh.get_output(0).get_geometry());
    EXPECT_EQ(editor::test::get_mesh_content(*mesh.get_output(0).get_geometry()), content);

    Geometry_graph_node& corner  = graph.add_region({{{0.0f, 0.0f}, {2.0f, 0.0f}, {2.0f, 1.0f}, {1.0f, 1.0f}, {1.0f, 2.0f}, {0.0f, 2.0f}}});
    Geometry_graph_node& pyramid = graph.add("extrusion", {{"end", "point"}, {"point", {0.5f, 0.5f}}, {"front", 0.0f}, {"back", -3.0f}}, {{"region", &corner}});
    expect_solid(*graph.get_mesh(pyramid), 0, 1, 3.0);
    const editor::Kit_extrusion_part* const pyramid_part = get_block<editor::Kit_extrusion_part>(pyramid);
    ASSERT_NE(pyramid_part, nullptr);
    ASSERT_TRUE(pyramid_part->get_shape().region);
    EXPECT_EQ(pyramid_part->get_shape().region->region, graph.get_region(corner));
    EXPECT_EQ(pyramid_part->get_shape().region->edges, (std::vector<uint32_t>{0, 1, 2, 3, 4, 5}));
    EXPECT_NE(graph.get_refusal(graph.add("extrusion", {{"end", "point"}}, {{"region", &plate}})).find("The region has 3 outlines and holes"), std::string::npos);
    Geometry_graph_node& profile = graph.add("profile", {{"rows", {{0.0f, 0.0f}, {1.0f, 0.0f}, {0.0f, 1.0f}}}});
    EXPECT_NE(graph.get_refusal(graph.add("extrusion", json::object(), {{"region", &plate}, {"outline", &profile}})).find("takes one of them"), std::string::npos);
}

TEST(Region_solids, a_lathe_turns_a_region_around_the_axis)
{
    constexpr int c_segments = 48;
    const double  around     = c_segments * std::sin(2.0 * c_pi / c_segments); // of a ring of this many points, 2 pi for a circle
    const json    parameters{{"segments", c_segments}};
    Solid_graph   graph;

    Geometry_graph_node& disc    = graph.add("region_circle", {{"radius", 0.25f}});
    Geometry_graph_node& moved   = graph.add("region_transform", {{"x", 1.0f}, {"y", 0.5f}}, {{"region", &disc}});
    const double         area    = erhe::geometry::region_area(*graph.get_region(moved));
    Geometry_graph_node&            torus_node = graph.add("lathe", parameters, {{"region", &moved}});
    const std::shared_ptr<Geometry> torus      = graph.get_mesh(torus_node);
    const editor::Kit_region_lathe_part* const torus_part = get_block<editor::Kit_region_lathe_part>(torus_node);
    ASSERT_NE(torus_part, nullptr);
    ASSERT_EQ(torus_part->get_surfaces().size(), 1u);
    EXPECT_EQ(torus_part->get_surfaces()[0].edge_count, graph.get_region(moved)->get_points().size());
    expect_solid(*torus, 1, 1, area * around);
    expect_kit_mesh(*torus);

    // A square tube: the hole is a surface of its own, which looks inward.
    Geometry_graph_node& tube = graph.add_region({{{1.0f, 0.0f}, {2.0f, 0.0f}, {2.0f, 1.0f}, {1.0f, 1.0f}}, {{1.25f, 0.25f}, {1.75f, 0.25f}, {1.75f, 0.75f}, {1.25f, 0.75f}}});
    expect_solid(*graph.get_mesh(graph.add("lathe", parameters, {{"region", &tube}})), 2, 2, 0.75 * 1.5 * around);

    // The mesh of the ring that a profile makes as a loop.
    Geometry_graph_node& ring    = graph.add_region({{{1.0f, 0.0f}, {2.0f, 0.0f}, {2.0f, 1.0f}, {1.0f, 1.0f}}});
    Geometry_graph_node& profile = graph.add("profile", {{"rows", {{1.0f, 0.0f}, {2.0f, 0.0f}, {2.0f, 1.0f}, {1.0f, 1.0f}}}});
    EXPECT_EQ(
        editor::test::get_mesh_content(*graph.get_mesh(graph.add("lathe", parameters, {{"region", &ring}}))),
        editor::test::get_mesh_content(*graph.get_mesh(graph.add("lathe", {{"segments", c_segments}, {"bottom", "loop"}, {"top", "loop"}}, {{"profile", &profile}})))
    );

    // On the axis: a cylinder with a cone on it, a bowl, and a ball with a hollow that is cut by the axis too.
    Geometry_graph_node& tower = graph.add_region({{{0.0f, 0.0f}, {1.0f, 0.0f}, {1.0f, 1.0f}, {0.0f, 2.0f}}});
    const std::shared_ptr<Geometry> tower_mesh = graph.get_mesh(graph.add("lathe", parameters, {{"region", &tower}}));
    expect_solid(*tower_mesh, 0, 1, (0.5 + (1.0 / 6.0)) * around);
    expect_kit_mesh(*tower_mesh);
    Geometry_graph_node& bowl = graph.add_region({{{0.0f, 0.0f}, {1.0f, 1.0f}, {0.75f, 1.0f}, {0.0f, 0.25f}}});
    expect_solid(*graph.get_mesh(graph.add("lathe", parameters, {{"region", &bowl}})), 0, 1, ((1.0 - (0.75 * 0.75 * 0.75)) / 6.0) * around);
    Geometry_graph_node& hollow = graph.add_region({{{0.0f, 0.0f}, {2.0f, 0.0f}, {2.0f, 3.0f}, {0.0f, 3.0f}, {0.0f, 2.0f}, {1.0f, 2.0f}, {1.0f, 1.0f}, {0.0f, 1.0f}}});
    Geometry_graph_node& hollow_node = graph.add("lathe", parameters, {{"region", &hollow}});
    expect_solid(*graph.get_mesh(hollow_node), 0, 2, (6.0 - 0.5) * around);

    // Two surfaces of one loop, each from the axis to the axis by 3 edges; the edges between them are on the axis.
    const editor::Kit_region_lathe_part* const hollow_part = get_block<editor::Kit_region_lathe_part>(hollow_node);
    ASSERT_NE(hollow_part, nullptr);
    ASSERT_EQ(hollow_part->get_surfaces().size(), 2u);
    for (const editor::Kit_region_lathe_part::Surface& surface : hollow_part->get_surfaces()) {
        const editor::Kit_region_section&       section = hollow_part->get_section();
        const editor::Kit_region_section::Loop& loop    = section.loops[surface.loop];
        EXPECT_EQ(surface.edge_count, 3u);
        EXPECT_EQ(section.points[loop.first + surface.first_edge].x, 0.0f);
        EXPECT_EQ(section.points[loop.first + ((surface.first_edge + surface.edge_count) % loop.count)].x, 0.0f);
    }

    EXPECT_NE(graph.get_refusal(graph.add("lathe", json::object(), {{"region", &disc}})).find("The region goes 0.25 m beyond the axis"), std::string::npos);
    Geometry_graph_node& touching = graph.add_region({{{0.0f, 0.5f}, {1.0f, 0.0f}, {1.0f, 1.0f}}});
    EXPECT_NE(graph.get_refusal(graph.add("lathe", json::object(), {{"region", &touching}})).find("The region touches the axis in a point at y = 0.5"), std::string::npos);
    Geometry_graph_node& close_by = graph.add_region({{{0.000005f, 0.0f}, {1.0f, 0.0f}, {1.0f, 1.0f}}});
    EXPECT_NE(graph.get_refusal(graph.add("lathe", json::object(), {{"region", &close_by}})).find("of the axis at y = 0"), std::string::npos);
    EXPECT_NE(graph.get_refusal(graph.add("lathe", json::object(), {{"region", &ring}, {"profile", &profile}})).find("takes one of them"), std::string::npos);
}

TEST(Region_solids, a_sweep_carries_a_region_with_holes)
{
    Solid_graph          graph;
    Geometry_graph_node& path = graph.add("formula_points", {{"rows", {"2 * sin(pi * i / 16); 0; 2 * cos(pi * i / 16)"}}, {"count", 9}});
    Geometry_graph_node& out  = graph.add("formula_points", {{"rows", {"sin(pi * i / 16); 0; cos(pi * i / 16)"}}, {"count", 9}});
    Geometry_graph_node& in   = graph.add("formula_points", {{"rows", {"-sin(pi * i / 16); 0; -cos(pi * i / 16)"}}, {"count", 9}});
    Geometry_graph_node& pipe = graph.add("region_boolean", {{"operation", "difference"}}, {{"a", &graph.add("region_circle", {{"radius", 0.25f}})}, {"b", &graph.add("region_circle", {{"radius", 0.1875f}})}});
    const double         area   = erhe::geometry::region_area(*graph.get_region(pipe));
    const double         length = 2.0 * 8.0 * std::sin(c_pi / 16.0); // each step is a slice of a lathe of 32 points
    for (Geometry_graph_node* const sides : {&out, &in}) { // either side of the path
        for (const char* const shading : {"by_angle", "smooth"}) {
            for (const char* const along : {"middle", "longest_cell"}) {
                Geometry_graph_node&            sweep    = graph.add("sweep", {{"up", {0.0f, 1.0f, 0.0f}}, {"shading", shading}, {"along", along}}, {{"centers", &path}, {"sides", sides}, {"region", &pipe}});
                const std::shared_ptr<Geometry> geometry = graph.get_mesh(sweep);
                expect_solid(*geometry, 1, 1, area * length);
                expect_kit_mesh(*geometry);
            }
        }
    }

    // A gutter: a concave section needs no pieces. Convex ones give the mesh of the section.
    Geometry_graph_node& line   = graph.add("formula_points", {{"rows", {"2 * i; 0.5 * i; 0"}}, {"count", 3}});
    Geometry_graph_node& gutter = graph.add_region({{{-0.5f, 0.0f}, {0.5f, 0.0f}, {0.5f, 0.5f}, {0.375f, 0.5f}, {0.375f, 0.125f}, {-0.375f, 0.125f}, {-0.375f, 0.5f}, {-0.5f, 0.5f}}});
    expect_solid(*graph.get_mesh(graph.add("sweep", {{"side_scale", 7.0f}}, {{"centers", &line}, {"region", &gutter}})), 0, 1, (0.125 + (2.0 * 0.125 * 0.375)) * 4.0);
    Geometry_graph_node& box     = graph.add("region_rectangle");
    Geometry_graph_node& section = graph.add("profile", {{"rows", {{-0.5f, -0.5f}, {0.5f, -0.5f}, {0.5f, 0.5f}, {-0.5f, 0.5f}}}});
    EXPECT_EQ(
        editor::test::get_mesh_content(*graph.get_mesh(graph.add("sweep", {{"side", {0.0f, 0.0f, -1.0f}}}, {{"centers", &line}, {"region", &box}}))),
        editor::test::get_mesh_content(*graph.get_mesh(graph.add("sweep", {{"side", {0.0f, 0.0f, -1.0f}}, {"side_scale", 1.0f}, {"up_scale", 1.0f}}, {{"centers", &line}, {"section", &section}})))
    );
    EXPECT_NE(graph.get_refusal(graph.add("sweep", json::object(), {{"centers", &line}, {"region", &box}, {"section", &section}})).find("takes one of them"), std::string::npos);
    EXPECT_NE(graph.get_refusal(graph.add("sweep", {{"side", {1.0f, 0.25f, 0.0f}}}, {{"centers", &line}, {"region", &box}})).find("encloses nothing"), std::string::npos);
}

TEST(Region_solids, a_function_has_the_distance_to_the_outline)
{
    Solid_graph          graph;
    Geometry_graph_node& target = graph.add_region({c_square, {{1.0f, 1.0f}, {3.0f, 1.0f}, {3.0f, 3.0f}, {1.0f, 3.0f}}, {{1.5f, 1.5f}, {2.5f, 1.5f}, {2.5f, 2.5f}, {1.5f, 2.5f}}, {{1.75f, 1.75f}, {2.25f, 1.75f}, {2.25f, 2.25f}, {1.75f, 2.25f}}, {{5.0f, 0.0f}, {6.0f, 0.0f}, {6.0f, 1.0f}}});
    Geometry_graph_node& node   = graph.add("region_to_sdf2d", json::object(), {{"region", &target}});
    const std::shared_ptr<const Region_2d> region = graph.get_region(target);
    EXPECT_EQ(node.get_warnings(), std::vector<std::string>{});
    const std::shared_ptr<const erhe::sdf::Sdf_function> function = node.get_output(0).get_sdf_function();
    ASSERT_TRUE(function);
    EXPECT_EQ(function->get_dimension(), 2);
    EXPECT_EQ(function->get_bounds().min, (glm::vec3{0.0f, 0.0f, 0.0f}));
    EXPECT_EQ(function->get_bounds().max, (glm::vec3{6.0f, 4.0f, 0.0f}));
    erhe::sdf::Sdf_scratch scratch;
    for (float x = -1.03f; x < 7.0f; x += 0.21f) {
        for (float y = -1.03f; y < 5.0f; y += 0.21f) {
            const glm::dvec2 p{x, y};
            double           distance = std::numeric_limits<double>::max();
            bool             is_inside = false;
            for (const Region_loop& loop : region->get_loops()) {
                for (uint32_t i = 0; i < loop.point_count; ++i) {
                    const glm::dvec2 a = erhe::geometry::region_to_meters(region->get_points()[loop.first_point + i]);
                    const glm::dvec2 b = erhe::geometry::region_to_meters(region->get_points()[loop.first_point + ((i + 1) % loop.point_count)]);
                    const double     t = std::clamp(glm::dot(p - a, b - a) / glm::dot(b - a, b - a), 0.0, 1.0);
                    distance = std::min(distance, glm::distance(p, a + (t * (b - a))));
                    if (((a.y <= p.y) != (b.y <= p.y)) && (p.x < (a.x + ((p.y - a.y) * (b.x - a.x) / (b.y - a.y))))) {
                        is_inside = !is_inside;
                    }
                }
            }
            EXPECT_NEAR(function->evaluate_point(glm::vec3{x, y, 0.0f}, scratch).x, is_inside ? -distance : distance, 1.0e-5) << x << " " << y;
        }
    }

    Geometry_graph_node& one = graph.add("region_to_sdf2d", json::object(), {{"region", &graph.add("region_rectangle")}});
    graph.evaluate();
    EXPECT_TRUE(one.get_output(0).get_sdf_function()->is_exact());
    Geometry_graph_node& fine = graph.add("region_to_sdf2d", json::object(), {{"region", &graph.add("region_circle", {{"chord_error", 0.00001f}})}});
    graph.evaluate();
    EXPECT_FALSE(fine.get_output(0).has_value());
    EXPECT_NE(graph.get_refusal(fine).find("points; a function takes up to 64"), std::string::npos);
}

TEST(Region_solids, wrong_inputs_are_told)
{
    Solid_graph          graph;
    Geometry_graph_node& box     = graph.add("region_rectangle");
    Geometry_graph_node& nothing = graph.add("region_offset", {{"delta", -2.0f}}, {{"region", &box}});
    Geometry_graph_node& wrong   = graph.add("region_circle", {{"radius", 0.0f}});
    Geometry_graph_node& path    = graph.add("formula_points", {{"rows", {"i; 0; 0"}}, {"count", 3}});
    const auto expect_refusal = [&graph](const char* const type, const json& parameters, const std::vector<std::pair<const char*, Geometry_graph_node*>>& links, const std::string& text) {
        const std::string refusal = graph.get_refusal(graph.add(type, parameters, links));
        EXPECT_NE(refusal.find(text), std::string::npos) << type << ": " << refusal;
    };
    expect_refusal("extrude_region",  json::object(), {}, "The input region has no link");
    expect_refusal("region_to_sdf2d", json::object(), {}, "The input region has no link");
    for (const char* const type : {"extrude_region", "region_to_sdf2d", "extrusion", "lathe"}) {
        expect_refusal(type, json::object(), {{"region", &nothing}}, "The region is empty");
        expect_refusal(type, json::object(), {{"region", &wrong}},   "The input region is linked to Region Circle, which gives no region");
    }
    expect_refusal("sweep", json::object(), {{"centers", &path}, {"region", &nothing}}, "The region is empty");
    expect_refusal("sweep", json::object(), {{"centers", &path}, {"region", &wrong}},   "which gives no region");
    expect_refusal("extrude_region", {{"front", 1.0f}, {"back", 1.0f}},      {{"region", &box}}, "The extrusion has no depth");
    expect_refusal("extrude_region", {{"front", 1.000005f}, {"back", 1.0f}}, {{"region", &box}}, "The depth is");
    expect_refusal("extrude_region", {{"front", 1.0e7f}},                    {{"region", &box}}, "it takes up to 1000000");
    Geometry_graph_node& fine = graph.add_region({{{0.5f, 0.0f}, {1.5f, 0.0f}, {1.5f, 1.0f}, {1.499995f, 1.0f}}});
    for (const char* const type : {"extrude_region", "extrusion", "lathe"}) {
        expect_refusal(type, json::object(), {{"region", &fine}}, "Region Simplify drops such points");
    }
    const std::shared_ptr<Geometry_graph_node> node = editor::make_geometry_graph_node(editor::test::get_empty_context(), "extrude_region");
    EXPECT_NE(node->refuse_parameters({{"front_slot", 16}}), "");
    EXPECT_NE(node->refuse_parameters({{"front_end", "shut"}}), "");
}

// Without offsets and sines the meshes have the same bits on every platform (doc/erhe/region_2d.md "Repeatability").
TEST(Region_solids, equal_bits_on_every_thread_and_platform)
{
    const auto make_meshes = []() -> std::vector<Mesh_content> {
        Solid_graph          graph;
        Geometry_graph_node& plate = add_plate(graph);
        Geometry_graph_node& path  = graph.add("formula_points", {{"rows", {"0.5 * i; 0; 0.25 * i * i"}}, {"count", 4}});
        return {
            editor::test::get_mesh_content(*graph.get_mesh(graph.add("extrude_region", json::object(), {{"region", &plate}}))),
            editor::test::get_mesh_content(*graph.get_mesh(graph.add("extrude_region", {{"axis", "y"}, {"map", "along"}}, {{"region", &plate}}))),
            editor::test::get_mesh_content(*graph.get_mesh(graph.add("sweep", {{"up", {0.0f, 0.25f, 0.0f}}, {"side", {-0.25f, 0.0f, 0.0f}}}, {{"centers", &path}, {"region", &plate}})))
        };
    };
    const std::vector<Mesh_content>        expected = make_meshes();
    std::vector<std::vector<Mesh_content>> results(8);
    std::vector<std::thread>               threads;
    for (std::vector<Mesh_content>& result : results) {
        threads.emplace_back([&result, &make_meshes]() { result = make_meshes(); });
    }
    for (std::thread& thread : threads) {
        thread.join();
    }
    for (const std::vector<Mesh_content>& result : results) {
        EXPECT_EQ(result, expected);
    }
    uint64_t   hash = 14695981039346656037u;
    const auto add  = [&hash](const uint32_t value) { hash = (hash ^ value) * 1099511628211u; };
    for (const Mesh_content& mesh : expected) {
        for (const float value : mesh.positions)               { add(std::bit_cast<uint32_t>(value)); }
        for (const float value : mesh.corner_texcoords)        { add(std::bit_cast<uint32_t>(value)); }
        for (const GEO::index_t value : mesh.facet_sizes)      { add(value); }
        for (const GEO::index_t value : mesh.corner_vertices)  { add(value); }
    }
    EXPECT_EQ(hash, 8924221933098173857u); // as first computed
}
