#include "level/floor_polygon.hpp"
#include "level/kit_shape.hpp"
#include "level/kit_shape_checks.hpp"
#include "level/kit_shape_library.hpp"

#include <geogram/mesh/mesh.h>
#include <glm/glm.hpp>
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

namespace {

auto l_shape() -> std::vector<glm::vec2>
{
    // Counter-clockwise seen from above, as make_floor_rectangle().
    return {{0.0f, 0.0f}, {0.0f, 4.0f}, {2.0f, 4.0f}, {2.0f, 2.0f}, {4.0f, 2.0f}, {4.0f, 0.0f}};
}

} // anonymous namespace

TEST(FloorPolygon, RectangleConnectorsSitInsetOnEachEdge)
{
    std::vector<glm::vec2> outline;
    editor::make_floor_rectangle(4.0f, 6.0f, outline);
    ASSERT_TRUE(editor::check_floor_outline(outline).empty());
    const editor::Floor_values values{};
    std::vector<editor::Kit_connector> connectors;
    editor::get_floor_connectors(outline, values, connectors);
    ASSERT_EQ(connectors.size(), 12u); // four wall-floor edge connectors, four floor connectors, then four rail connectors
    // Edge 0 runs along x = -2: its connector is 0.125 m inside, at the top, its up axis toward +x.
    EXPECT_NEAR(connectors[0].position.x, -2.0f + 0.125f, 1.0e-6f);
    EXPECT_NEAR(connectors[0].position.y, values.thickness, 1.0e-6f);
    EXPECT_NEAR(connectors[0].position.z, 0.0f, 1.0e-6f);
    EXPECT_NEAR(connectors[0].up.x, 1.0f, 1.0e-6f);
    EXPECT_NEAR(connectors[0].outward.y, 1.0f, 1.0e-6f);
    EXPECT_TRUE(connectors[0].types.contains(editor::Kit_connector_type::wall_floor));
    EXPECT_STREQ(connectors[3].name, "edge_3");
    // The floor connectors: on the edge's midpoint, at the top, facing out.
    EXPECT_STREQ(connectors[4].name, "floor_0");
    EXPECT_NEAR(connectors[4].position.x, -2.0f, 1.0e-6f);
    EXPECT_NEAR(connectors[4].outward.x, -1.0f, 1.0e-6f);
    EXPECT_TRUE(connectors[4].types.contains(editor::Kit_connector_type::floor));
    // C10.2: the rail connectors: rail_inset inside the edge, on the middle of the edge's rail span, facing up, hosts.
    EXPECT_STREQ(connectors[8].name, "rail_0");
    EXPECT_NEAR(connectors[8].position.x, -2.0f + values.rail_inset, 1.0e-6f);
    EXPECT_NEAR(connectors[8].position.y, values.thickness, 1.0e-6f);
    EXPECT_NEAR(connectors[8].position.z, 0.0f, 1.0e-6f);
    EXPECT_NEAR(connectors[8].outward.y, 1.0f, 1.0e-6f);
    EXPECT_NEAR(connectors[8].up.x, 1.0f, 1.0e-6f);
    EXPECT_TRUE(connectors[8].types.bits == editor::Kit_connector_types::of(editor::Kit_connector_type::rail).bits);
    EXPECT_EQ(connectors[8].types.rail_end, editor::Kit_rail_end::host);
    connectors.resize(4);
    for (const editor::Kit_connector& connector : connectors) {
        // Every wall-floor connector is half a wall thickness inside the rectangle's edge.
        const float inside = std::min(2.0f - std::abs(connector.position.x), 3.0f - std::abs(connector.position.z));
        EXPECT_NEAR(inside, 0.125f, 1.0e-6f) << connector.name;
    }
    EXPECT_NEAR(editor::get_floor_edge_length(outline, 0), 6.0f, 1.0e-6f);
    EXPECT_NEAR(editor::get_floor_edge_length(outline, 1), 4.0f, 1.0e-6f);
}

TEST(FloorPolygon, ReversedWindingKeepsConnectorsInside)
{
    std::vector<glm::vec2> outline = l_shape();
    std::vector<glm::vec2> reversed(outline.rbegin(), outline.rend());
    std::vector<editor::Kit_connector> connectors;
    editor::get_floor_connectors(reversed, editor::Floor_values{}, connectors);
    for (std::size_t i = 0; i < reversed.size(); ++i) {
        const glm::vec2 inward = editor::get_floor_edge_inward(reversed, i);
        const glm::vec2 mid    = 0.5f * (reversed[i] + reversed[(i + 1) % reversed.size()]);
        const glm::vec2 probe  = mid + (0.01f * inward);
        // The probe point just inside an edge of the L lies inside the L.
        const bool in_l = (probe.x > 0.0f) && (probe.y > 0.0f) && (probe.x < 4.0f) && (probe.y < 4.0f) && !((probe.x > 2.0f) && (probe.y > 2.0f));
        EXPECT_TRUE(in_l) << i;
    }
}

TEST(FloorPolygon, OutlineChecksRefuse)
{
    EXPECT_FALSE(editor::check_floor_outline(std::vector<glm::vec2>{{0.0f, 0.0f}, {1.0f, 0.0f}}).empty());
    const std::vector<glm::vec2> bow_tie{{0.0f, 0.0f}, {2.0f, 2.0f}, {2.0f, 0.0f}, {0.0f, 2.0f}};
    EXPECT_NE(editor::check_floor_outline(bow_tie).find("cross"), std::string::npos);
    const std::vector<glm::vec2> short_edge{{0.0f, 0.0f}, {0.0f, 2.0f}, {0.001f, 2.0f}, {2.0f, 0.0f}};
    EXPECT_NE(editor::check_floor_outline(short_edge).find("shorter"), std::string::npos);
    const std::vector<glm::vec2> l = l_shape();
    std::vector<glm::vec2> reversed(l.rbegin(), l.rend());
    EXPECT_TRUE(editor::check_floor_outline(l).empty());
    EXPECT_NE(editor::check_floor_outline_change(l, reversed).find("inside out"), std::string::npos);
}

TEST(FloorPolygon, ConcaveMeshIsClosedAndCovers)
{
    const std::vector<glm::vec2> l = l_shape();
    GEO::Mesh mesh{3, true};
    ASSERT_TRUE(editor::make_floor_mesh(l, editor::Floor_values{}, mesh).empty());
    // Two caps of four triangles each (six corners) and six side quads.
    EXPECT_EQ(mesh.facets.nb(), 4u + 4u + 6u);
    EXPECT_EQ(mesh.vertices.nb(), 12u);
    // Upward facet areas sum to the L's area (12 square meters).
    double up_area = 0.0;
    for (GEO::index_t f = 0; f < mesh.facets.nb(); ++f) {
        if (mesh.facets.nb_vertices(f) != 3) {
            continue;
        }
        const auto corner = [&](const GEO::index_t k) -> glm::vec3 {
            const float* const p = mesh.vertices.single_precision_point_ptr(mesh.facets.vertex(f, k));
            return glm::vec3{p[0], p[1], p[2]};
        };
        const glm::vec3 n = glm::cross(corner(1) - corner(0), corner(2) - corner(0));
        if (n.y > 0.0f) {
            up_area += 0.5 * static_cast<double>(n.y);
        }
    }
    EXPECT_NEAR(up_area, 12.0, 1.0e-4);
    // T4: every face carries texture coordinate 0 mapped in its own plane.
    const editor::Kit_texcoord_report texcoords = editor::check_kit_texcoords(mesh, editor::Kit_normal_style::smooth_with_hard_edges, 20.0f);
    EXPECT_EQ(texcoords.failure_count(), 0u) << (texcoords.problems.empty() ? std::string{"none"} : texcoords.problems.front());
    EXPECT_EQ(texcoords.facet_count, mesh.facets.nb());
}

// C7.1: every mapping names a parameter (length) or a slot (material) of its shape.
TEST(FloorPolygon, EveryPropertyMappingNamesItsTarget)
{
    static const editor::Kit_shape_library library;
    std::size_t mapped_shapes = 0;
    for (const editor::Kit_shape_definition& shape : library.get_shapes()) {
        if (!shape.property_mappings.empty()) {
            ++mapped_shapes;
        }
        for (const editor::Kit_property_mapping& mapping : shape.property_mappings) {
            if (editor::get_kind(mapping.property) == editor::Kit_property_kind::material) {
                EXPECT_NE(std::find(shape.material_slots.begin(), shape.material_slots.end(), mapping.target), shape.material_slots.end())
                    << shape.id << " " << mapping.target;
            } else {
                const std::optional<std::size_t> index = shape.find_parameter(mapping.target);
                ASSERT_TRUE(index.has_value()) << shape.id << " " << mapping.target;
                EXPECT_EQ(shape.parameters[index.value()].type, editor::Kit_parameter_type::float_value) << shape.id << " " << mapping.target;
            }
        }
    }
    EXPECT_EQ(mapped_shapes, 7u); // the wall run shapes (K3.3) and the riders railing, battlement, entablature (K13)
}

TEST(FloorPolygon, WallSuppliesOverItsEndsAndTop)
{
    static const editor::Kit_shape_library library;
    const editor::Kit_shape_definition* const wall = library.find("architecture.wall");
    ASSERT_NE(wall, nullptr);
    const editor::Kit_parameter_values values = editor::make_default_values(*wall, 1.0f, 3.0f);
    const std::array<std::string_view, 1> materials{"Kit Plaster"};
    const editor::Kit_piece_view view{.values = &values, .slot_materials = materials};
    std::vector<editor::Kit_connector> connectors;
    editor::get_shape_connectors(values, connectors);
    editor::Kit_supply_list supply;
    for (std::size_t i = 0; i < connectors.size(); ++i) {
        wall->get_supply(view, connectors[i].name, supply);
        const std::string_view name{connectors[i].name};
        if ((name == "start") || (name == "end")) {
            ASSERT_EQ(supply.get().size(), 3u) << name;
            EXPECT_NEAR(supply.find(editor::Kit_standard_property::wall_thickness)->length, 0.25f, 1.0e-6f);
            EXPECT_NEAR(supply.find(editor::Kit_standard_property::room_height)->length, 3.0f, 1.0e-6f);
            EXPECT_EQ(supply.find(editor::Kit_standard_property::wall_material)->material, "Kit Plaster");
            EXPECT_EQ(supply.find(editor::Kit_standard_property::wall_material)->priority, editor::c_wall_supply_priority);
            EXPECT_EQ(supply.find(editor::Kit_standard_property::child_length), nullptr);
        } else if (name == "top") {
            // C10.2: a rider on the top takes the wall's length and thickness.
            ASSERT_EQ(supply.get().size(), 2u);
            EXPECT_EQ(supply.find(editor::Kit_standard_property::child_length)->length, values.get_float("length"));
            EXPECT_EQ(supply.find(editor::Kit_standard_property::child_length)->priority, editor::c_wall_supply_priority);
            EXPECT_NEAR(supply.find(editor::Kit_standard_property::wall_thickness)->length, 0.25f, 1.0e-6f);
        } else {
            EXPECT_TRUE(supply.get().empty()) << name;
        }
    }
}

// C7.1, L9: walls standing on each edge connector at the lengths the floor supplies meet at their end connectors.
TEST(FloorPolygon, WallsAtSuppliedLengthsMeetAtTheCorners)
{
    {
        const std::vector<glm::vec2> outline{{-2.0f, -3.0f}, {-2.0f, 3.0f}, {2.0f, 3.0f}, {2.0f, -3.0f}};
        const editor::Floor_values values{};
        std::vector<editor::Kit_connector> connectors;
        editor::get_floor_connectors(outline, values, connectors);
        editor::Kit_supply_list supply;
        const std::size_t n = outline.size();
        std::vector<std::pair<glm::vec2, glm::vec2>> ends; // per edge: the wall's end toward corner i and toward corner i + 1
        for (std::size_t i = 0; i < n; ++i) {
            editor::get_floor_supply(outline, values, "Kit Plaster", i, supply);
            const float length = supply.find(editor::Kit_standard_property::child_length)->length;
            EXPECT_EQ(supply.find(editor::Kit_standard_property::child_length)->priority, editor::c_floor_supply_priority);
            const glm::vec2 center{connectors[i].position.x, connectors[i].position.z};
            const glm::vec2 along = glm::normalize(outline[(i + 1) % n] - outline[i]);
            ends.emplace_back(center - (0.5f * length * along), center + (0.5f * length * along));
        }
        for (std::size_t i = 0; i < n; ++i) {
            EXPECT_NEAR(glm::length(ends[i].second - ends[(i + 1) % n].first), 0.0f, 1.0e-5f) << i;
        }
    }
}

//
// C10 riders (design K13).
//

namespace {

// The plan point of a connector frame's local position under a join pose.
[[nodiscard]] auto joined_point(const editor::Kit_join_pose& pose, const glm::vec3& local) -> glm::vec3
{
    return pose.position + (pose.rotation * local);
}

} // anonymous namespace

// C10.3: the riders map child.length onto their length and stand by a base that accepts rail and generic.
TEST(FloorPolygon, RidersMapTheirLengthAndRideByTheirBase)
{
    static const editor::Kit_shape_library library;
    for (const char* const id : {"architecture.railing", "architecture.battlement", "architecture.entablature"}) {
        const editor::Kit_shape_definition* const shape = library.find(id);
        ASSERT_NE(shape, nullptr) << id;
        const std::vector<editor::Kit_property_mapping>::const_iterator mapping = std::find_if(shape->property_mappings.begin(), shape->property_mappings.end(), [](const editor::Kit_property_mapping& m) {
            return m.property == editor::Kit_standard_property::child_length;
        });
        ASSERT_NE(mapping, shape->property_mappings.end()) << id;
        EXPECT_STREQ(mapping->target, "length") << id;
        std::vector<editor::Kit_connector> connectors;
        editor::get_shape_connectors(editor::make_default_values(*shape, 1.0f, 3.0f), connectors);
        const editor::Kit_connector* const base = editor::find_connector(connectors, "base");
        ASSERT_NE(base, nullptr) << id;
        EXPECT_TRUE(base->types.contains(editor::Kit_connector_type::rail) && base->types.contains(editor::Kit_connector_type::generic)) << id;
        EXPECT_EQ(base->types.rail_end, editor::Kit_rail_end::rider) << id;
    }
    // The battlement takes the wall's thickness too.
    const editor::Kit_shape_definition* const battlement = library.find("architecture.battlement");
    EXPECT_TRUE(std::any_of(battlement->property_mappings.begin(), battlement->property_mappings.end(), [](const editor::Kit_property_mapping& m) {
        return (m.property == editor::Kit_standard_property::wall_thickness) && (std::string_view{m.target} == "thickness");
    }));
}

// C10.2, C10.3: a wall's top hosts riders, and a rider joined there with no twist runs along the wall.
TEST(FloorPolygon, RiderOnAWallTopRunsAlongTheWall)
{
    static const editor::Kit_shape_library library;
    const editor::Kit_shape_definition* const wall    = library.find("architecture.wall");
    const editor::Kit_shape_definition* const railing = library.find("architecture.railing");
    std::vector<editor::Kit_connector> wall_connectors;
    std::vector<editor::Kit_connector> railing_connectors;
    editor::get_shape_connectors(editor::make_default_values(*wall, 1.0f, 3.0f), wall_connectors);
    editor::get_shape_connectors(editor::make_default_values(*railing, 1.0f, 3.0f), railing_connectors);
    const editor::Kit_connector* const top  = editor::find_connector(wall_connectors, "top");
    const editor::Kit_connector* const base = editor::find_connector(railing_connectors, "base");
    ASSERT_TRUE((top != nullptr) && (base != nullptr));
    EXPECT_TRUE(top->types.contains(editor::Kit_connector_type::rail) && top->types.contains(editor::Kit_connector_type::generic));
    EXPECT_EQ(top->types.rail_end, editor::Kit_rail_end::host);
    EXPECT_TRUE(editor::is_rail_host_of(*top, *base));
    EXPECT_FALSE(editor::is_rail_host_of(*base, *top));
    const editor::Kit_join_pose pose = editor::join_connectors(*base, *top, 0, 0.0f);
    const glm::vec3 x = pose.rotation * glm::vec3{1.0f, 0.0f, 0.0f};
    EXPECT_NEAR(x.x, 1.0f, 1.0e-5f);
    EXPECT_NEAR(pose.position.y, top->position.y, 1.0e-5f);
}

// C10.2, L26: riders standing on the rail connectors at the lengths the floor supplies meet at the crossings of their
// lines, at right corners, at other angles and at a reflex corner.
TEST(FloorPolygon, RidersAtSuppliedLengthsMeetWhereTheirLinesCross)
{
    static const editor::Kit_shape_library library;
    const editor::Kit_shape_definition* const railing = library.find("architecture.railing");
    std::vector<editor::Kit_connector> railing_connectors;
    editor::get_shape_connectors(editor::make_default_values(*railing, 1.0f, 3.0f), railing_connectors);
    const editor::Kit_connector base = *editor::find_connector(railing_connectors, "base");
    const std::vector<std::vector<glm::vec2>> outlines{
        {{-2.0f, -3.0f}, {-2.0f, 3.0f}, {2.0f, 3.0f}, {2.0f, -3.0f}},
        {{0.0f, 0.0f}, {1.0f, 5.0f}, {6.0f, 4.0f}, {5.0f, -1.0f}},
        l_shape()
    };
    for (const std::vector<glm::vec2>& outline : outlines) {
        for (const float inset : {0.0f, 0.1f, 0.3f}) {
            editor::Floor_values values{};
            values.rail_inset = inset;
            std::vector<editor::Kit_connector> connectors;
            editor::get_floor_connectors(outline, values, connectors);
            const std::size_t n = outline.size();
            ASSERT_EQ(connectors.size(), 3 * n);
            editor::Kit_supply_list supply;
            std::vector<std::pair<glm::vec3, glm::vec3>> ends; // per edge: the rider's start and end in the floor's frame
            for (std::size_t i = 0; i < n; ++i) {
                const editor::Kit_connector& rail = connectors[(2 * n) + i];
                ASSERT_STREQ(rail.name, editor::get_floor_rail_connector_name(i));
                editor::get_floor_connector_supply(outline, values, "Kit Plaster", rail.name, supply);
                ASSERT_EQ(supply.get().size(), 1u);
                const float length = supply.find(editor::Kit_standard_property::child_length)->length;
                EXPECT_EQ(supply.find(editor::Kit_standard_property::child_length)->priority, editor::c_floor_supply_priority);
                // The rider joined with no twist: its x axis runs along the edge, its start toward corner i.
                const editor::Kit_join_pose pose = editor::join_connectors(base, rail, 0, 0.0f);
                const glm::vec3 x = pose.rotation * glm::vec3{1.0f, 0.0f, 0.0f};
                const glm::vec2 along = glm::normalize(outline[(i + 1) % n] - outline[i]);
                EXPECT_NEAR(std::abs(glm::dot(glm::vec2{x.x, x.z}, along)), 1.0f, 1.0e-5f);
                glm::vec3 start = joined_point(pose, glm::vec3{-0.5f * length, 0.0f, 0.0f});
                glm::vec3 end   = joined_point(pose, glm::vec3{ 0.5f * length, 0.0f, 0.0f});
                if (glm::dot(glm::vec2{end.x - start.x, end.z - start.z}, along) < 0.0f) {
                    std::swap(start, end);
                }
                // Every rider point is rail_inset inside its edge.
                const glm::vec2 inward = editor::get_floor_edge_inward(outline, i);
                EXPECT_NEAR(glm::dot(glm::vec2{start.x, start.z} - outline[i], inward), inset, 1.0e-4f);
                ends.emplace_back(start, end);
            }
            for (std::size_t i = 0; i < n; ++i) {
                EXPECT_NEAR(glm::length(ends[i].second - ends[(i + 1) % n].first), 0.0f, 1.0e-4f) << i << " inset " << inset;
            }
        }
    }
}

// C10.2: a span shorter than a rider's least length supplies no length; the edge's other families supply apart.
TEST(FloorPolygon, RailSupplyDispatchesByConnectorName)
{
    std::vector<glm::vec2> outline;
    editor::make_floor_rectangle(4.0f, 6.0f, outline);
    editor::Floor_values values{};
    editor::Kit_supply_list supply;
    editor::get_floor_connector_supply(outline, values, "Kit Plaster", "edge_1", supply);
    EXPECT_EQ(supply.get().size(), 4u);
    EXPECT_NEAR(supply.find(editor::Kit_standard_property::child_length)->length, 4.0f - values.wall_thickness, 1.0e-5f);
    editor::get_floor_connector_supply(outline, values, "Kit Plaster", "rail_1", supply);
    ASSERT_EQ(supply.get().size(), 1u);
    EXPECT_NEAR(supply.find(editor::Kit_standard_property::child_length)->length, 4.0f - (2.0f * values.rail_inset), 1.0e-5f);
    editor::get_floor_connector_supply(outline, values, "Kit Plaster", "floor_1", supply);
    EXPECT_TRUE(supply.get().empty());
    editor::get_floor_connector_supply(outline, values, "Kit Plaster", "rail_9", supply);
    EXPECT_TRUE(supply.get().empty());
    values.rail_inset = 1.99f; // the 4 m edge's span: 0.02 m
    editor::get_floor_connector_supply(outline, values, "Kit Plaster", "rail_1", supply);
    EXPECT_TRUE(supply.get().empty());
    // The names parse into their families.
    const std::optional<editor::Floor_connector_name> rail = editor::parse_floor_connector_name("rail_3", 4);
    ASSERT_TRUE(rail.has_value());
    EXPECT_EQ(rail->family, editor::Floor_connector_family::rail);
    EXPECT_EQ(rail->edge, 3u);
    EXPECT_EQ(editor::parse_floor_connector_name("rail_4", 4)->edge, 4u);
    EXPECT_FALSE(editor::parse_floor_connector_name("top", 4).has_value());
}

// K13: rail joins a host and a rider only, along the host's run: two hosts never join over it, and a rider turned a
// quarter is no join, also when the frames ask for one.
TEST(FloorPolygon, RailJoinsAHostAndARiderAlongTheRun)
{
    const editor::Kit_shape_library   library;
    const editor::Kit_shape_definition* const wall    = library.find("architecture.wall");
    const editor::Kit_shape_definition* const railing = library.find("architecture.railing");
    ASSERT_NE(wall, nullptr);
    ASSERT_NE(railing, nullptr);
    std::vector<editor::Kit_connector> wall_connectors;
    std::vector<editor::Kit_connector> railing_connectors;
    std::vector<editor::Kit_connector> floor_connectors;
    editor::get_shape_connectors(editor::make_default_values(*wall, 1.0f, 3.0f), wall_connectors);
    editor::get_shape_connectors(editor::make_default_values(*railing, 1.0f, 3.0f), railing_connectors);
    std::vector<glm::vec2> outline;
    editor::make_floor_rectangle(4.0f, 4.0f, outline);
    editor::get_floor_connectors(outline, editor::Floor_values{}, floor_connectors);
    const editor::Kit_connector top  = *editor::find_connector(wall_connectors, "top");
    const editor::Kit_connector base = *editor::find_connector(railing_connectors, "base");
    const editor::Kit_connector rail = *editor::find_connector(floor_connectors, "rail_0");
    EXPECT_FALSE(editor::is_compatible(top, rail)); // two hosts
    EXPECT_TRUE(editor::is_compatible(base, rail));
    EXPECT_TRUE(editor::is_compatible(base, top));
    EXPECT_TRUE(editor::is_compatible(top, top));   // over generic, as before riders
    EXPECT_FALSE(editor::get_join_types(top.types, top.types).contains(editor::Kit_connector_type::rail));
    for (const int twist : {0, 1, 2, 3}) {
        EXPECT_EQ(editor::is_join_twist_allowed(base.types, top.types, twist), (twist % 2) == 0) << twist;
        EXPECT_EQ(editor::is_join_twist_allowed(rail.types, base.types, twist), (twist % 2) == 0) << twist;
        EXPECT_TRUE(editor::is_join_twist_allowed(top.types, top.types, twist)) << twist;
    }
    // A railing lying a quarter turn off the wall's run: the nearest allowed twist is a half step, never the quarter.
    editor::Kit_connector turned = base;
    turned.up = glm::vec3{1.0f, 0.0f, 0.0f};
    EXPECT_EQ(editor::closest_join_twist(turned, top) % 2, 0);
    EXPECT_EQ(editor::choose_twist_about_axis(turned, top, glm::vec3{0.0f, 1.0f, 0.0f}) % 2, 0);
}
