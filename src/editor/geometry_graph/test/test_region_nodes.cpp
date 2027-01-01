#include "geometry_graph/test/group_instance.hpp"

#include "geometry_graph/geometry_graph.hpp"
#include "geometry_graph/geometry_graph_node.hpp"
#include "geometry_graph/geometry_graph_node_factory.hpp"
#include "geometry_graph/nodes/group_nodes.hpp"
#include "geometry_graph/nodes/shown_text_node.hpp"

#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/region_2d.hpp"
#include "erhe_graph/pin.hpp"

#include <geogram/mesh/mesh.h>
#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <memory>
#include <numbers>
#include <string>
#include <utility>
#include <vector>

// The region nodes (doc/editor/geometry_nodes.md "Regions").
namespace {

using editor::Geometry_graph_node;
using editor::Geometry_payload;
using erhe::geometry::Region_2d;
using erhe::geometry::Region_loop_kind;
using erhe::geometry::Region_status;
using json = nlohmann::json;

constexpr double c_pi          = std::numbers::pi;
constexpr double c_chord_error = 0.001; // the default of the nodes

// Gives what the test states.
class Payload_node : public Geometry_graph_node
{
public:
    explicit Payload_node(const Geometry_payload& payload)
        : Geometry_graph_node{"Payload"}
    {
        make_output_pin(editor::Geometry_pin_key::region, "region");
        set_output(0, payload);
    }
};

class Region_graph
{
public:
    ~Region_graph() noexcept
    {
        for (const std::shared_ptr<Geometry_graph_node>& node : m_nodes) {
            graph.unregister_node(node.get());
        }
    }

    auto add(const std::shared_ptr<Geometry_graph_node>& node) -> Geometry_graph_node&
    {
        m_nodes.push_back(node);
        graph.register_node(node.get());
        return *node;
    }
    auto add(const std::string& type, const json& parameters = json::object()) -> Geometry_graph_node&
    {
        const std::shared_ptr<Geometry_graph_node> node = editor::make_geometry_graph_node(editor::test::get_empty_context(), type);
        node->read_parameters(parameters);
        EXPECT_EQ(node->get_refused_parameters(), "") << type;
        return add(node);
    }
    void link(Geometry_graph_node& source, Geometry_graph_node& sink, const std::size_t slot)
    {
        ASSERT_NE(graph.connect(&source.get_output_pins().at(0), &sink.get_input_pins().at(slot)), nullptr);
        sink.mark_dirty();
    }
    // The node has a region and no warning.
    [[nodiscard]] auto run(const Geometry_graph_node& node) -> Region_2d
    {
        graph.evaluate();
        EXPECT_EQ(node.get_warnings(), std::vector<std::string>{});
        const std::shared_ptr<const Region_2d> region = node.get_output(0).get_region();
        EXPECT_TRUE(region);
        return region ? *region : Region_2d{};
    }
    // The node has no region and tells why: as its warning and as the problem of a kit shape.
    [[nodiscard]] auto run_refused(const Geometry_graph_node& node) -> std::string
    {
        graph.evaluate();
        EXPECT_FALSE(node.get_output(0).has_value());
        EXPECT_EQ(node.get_warnings(), std::vector<std::string>{"No output: " + node.get_evaluation_problem()});
        return node.get_evaluation_problem();
    }

    editor::Geometry_graph graph;

private:
    std::vector<std::shared_ptr<Geometry_graph_node>> m_nodes;
};

[[nodiscard]] auto run_source(const std::string& type, const json& parameters) -> Region_2d
{
    Region_graph test;
    return test.run(test.add(type, parameters));
}

[[nodiscard]] auto refuse_source(const std::string& type, const json& parameters) -> std::string
{
    Region_graph test;
    return test.run_refused(test.add(type, parameters));
}

[[nodiscard]] auto get_hole_count(const Region_2d& region) -> std::ptrdiff_t
{
    return std::ranges::count(region.get_loops(), Region_loop_kind::hole, &erhe::geometry::Region_loop::kind);
}

[[nodiscard]] auto get_names(const Region_2d& region) -> std::vector<std::string>
{
    std::vector<std::string> names(region.get_names().begin(), region.get_names().end());
    std::ranges::sort(names);
    return names;
}

// The points of the outline lie on the curve, so it is smaller, by at most the chord error along its length.
void expect_curved_area(const Region_2d& region, const double area, const double curve_length, const double chord_error = c_chord_error)
{
    EXPECT_LE(erhe::geometry::region_area(region), area + 1.0e-5);
    EXPECT_GE(erhe::geometry::region_area(region), area - (curve_length * chord_error) - 1.0e-5);
}

[[nodiscard]] auto get_size(const Region_2d& region) -> glm::dvec2
{
    glm::dvec2 min{0.0};
    glm::dvec2 max{0.0};
    EXPECT_TRUE(erhe::geometry::region_bounds(region, min, max));
    return max - min;
}

// Two points for each tooth flank and arc of a gear about 0.
[[nodiscard]] auto make_gear_rows(const char* const sign) -> json
{
    return {
        {"rows", {std::string{"a = "} + sign + "2 * pi / n", "0.9 * cos(a * i); 0.9 * sin(a * i)", "0.9 * cos(a * (i + 0.4)); 0.9 * sin(a * (i + 0.4))",
                  "cos(a * (i + 0.5)); sin(a * (i + 0.5))", "cos(a * (i + 0.9)); sin(a * (i + 0.9))"}},
        {"count", 64}
    };
}

} // anonymous namespace

TEST(Region_nodes, sources_have_the_area_of_their_formula)
{
    const Region_2d square = run_source("region_rectangle", {{"size_x", 2.0f}, {"size_y", 0.5f}});
    EXPECT_EQ(square.get_points().size(), 4u);
    EXPECT_EQ(erhe::geometry::region_area(square), 1.0);
    EXPECT_EQ(get_names(square), std::vector<std::string>{});

    const Region_2d rounded = run_source("region_rectangle", {{"size_x", 2.0f}, {"size_y", 1.0f}, {"corner_radius", 0.25f}, {"edge_name", "rim"}});
    expect_curved_area(rounded, 2.0 - ((4.0 - c_pi) * 0.0625), 2.0 * c_pi * 0.25);
    EXPECT_EQ(get_size(rounded), (glm::dvec2{2.0, 1.0}));
    EXPECT_EQ(get_names(rounded), std::vector<std::string>{"rim"});
    EXPECT_TRUE(std::ranges::all_of(rounded.get_edge_names(), [](const int32_t name) { return name == 0; }));

    const Region_2d circle = run_source("region_circle", {{"radius", 2.0f}});
    expect_curved_area(circle, 4.0 * c_pi, 4.0 * c_pi);
    const Region_2d coarse = run_source("region_circle", {{"radius", 2.0f}, {"chord_error", 0.1f}});
    expect_curved_area(coarse, 4.0 * c_pi, 4.0 * c_pi, 0.1);
    EXPECT_LT(coarse.get_points().size(), circle.get_points().size());

    expect_curved_area(run_source("region_ellipse", {{"radius_x", 2.0f}, {"radius_y", 0.5f}}), c_pi, 9.0);
    const Region_2d slot = run_source("region_slot", {{"length", 3.0f}, {"width", 1.0f}});
    expect_curved_area(slot, 2.0 + (0.25 * c_pi), c_pi);
    EXPECT_EQ(get_size(slot), (glm::dvec2{3.0, 1.0}));

    const Region_2d hexagon = run_source("region_polygon", {{"sides", 6}, {"circumradius", 1.0f}});
    EXPECT_EQ(hexagon.get_points().size(), 6u);
    EXPECT_NEAR(erhe::geometry::region_area(hexagon), 1.5 * std::sqrt(3.0), 1.0e-5);
    const double corner = (std::sqrt(3.0) / 2.0) * 0.25; // of a hexagon with the inradius 1/4, whose middle is the circle
    expect_curved_area(run_source("region_polygon", {{"sides", 6}, {"circumradius", 1.0f}, {"corner_radius", 0.25f}}), (1.5 * std::sqrt(3.0)) - (corner - (c_pi * 0.0625)), c_pi * 0.5);
}

TEST(Region_nodes, the_largest_corner_radius_gives_a_round_form)
{
    expect_curved_area(run_source("region_rectangle", {{"size_x", 0.3f}, {"size_y", 0.3f}, {"corner_radius", 0.15f}}), c_pi * 0.0225, c_pi * 0.3);
    expect_curved_area(run_source("region_slot", {{"length", 0.3f}, {"width", 0.3f}}), c_pi * 0.0225, c_pi * 0.3);
    for (const int sides : {3, 4, 5, 6, 17, 64}) {
        const double inradius = std::cos(c_pi / sides);
        expect_curved_area(run_source("region_polygon", {{"sides", sides}, {"circumradius", 1.0f}, {"corner_radius", static_cast<float>(inradius)}}), c_pi * inradius * inradius, 2.0 * c_pi);
    }
}

TEST(Region_nodes, wrong_values_of_a_source_are_told)
{
    EXPECT_EQ(refuse_source("region_rectangle", {{"size_x", 0.0f}}), "The size x is 0 m; it takes more than 0");
    EXPECT_EQ(refuse_source("region_rectangle", {{"size_y", -1.0f}}), "The size y is -1 m; it takes more than 0");
    EXPECT_EQ(refuse_source("region_rectangle", {{"corner_radius", 0.75f}}), "The corner radius is 0.75 m; here it takes 0 to 0.5");
    EXPECT_EQ(refuse_source("region_circle",    {{"radius", -1.0f}}), "The radius is -1 m; it takes more than 0");
    EXPECT_EQ(refuse_source("region_circle",    {{"chord_error", 0.0f}}), "The chord error is 0 m; it takes 0.000001 or more");
    EXPECT_EQ(refuse_source("region_circle",    {{"radius", 1.0e6f}, {"chord_error", 1.0e-6f}}), "the chord error asks for too many points");
    EXPECT_EQ(refuse_source("region_circle",    {{"radius", 1.0e8f}, {"chord_error", 1000.0f}}), "a point is more than 4194304 m from the origin");
    EXPECT_EQ(refuse_source("region_ellipse",   {{"radius_y", 0.0f}}), "The radius y is 0 m; it takes more than 0");
    EXPECT_EQ(refuse_source("region_slot",      {{"length", 0.5f}, {"width", 1.0f}}), "The length 0.5 m is less than the width 1 m");
    EXPECT_EQ(refuse_source("region_polygon",   {{"sides", 2}}), "2 sides; a polygon takes 3 to 1024");
    EXPECT_EQ(refuse_source("region_polygon",   {{"sides", 4}, {"circumradius", 1.0f}, {"corner_radius", 1.0f}}).substr(0, 47), "The corner radius is 1 m; here it takes 0 to 0.");
    EXPECT_EQ(refuse_source("region_rectangle", {{"size_x", 1.0e-7f}}), "the outline encloses no area");
    EXPECT_EQ(refuse_source("region_from_profile", json::object()), "There is no profile");
    for (const char* const type : {"region_boolean", "region_offset", "region_fillet", "region_transform", "region_simplify"}) {
        EXPECT_EQ(refuse_source(type, json::object()), (std::string_view{type} == "region_boolean") ? "The input a has no link" : "The input region has no link") << type;
    }
    const std::shared_ptr<Geometry_graph_node> node = editor::make_geometry_graph_node(editor::test::get_empty_context(), "region_boolean");
    EXPECT_NE(node->refuse_parameters({{"operation", "both"}}), "");
    EXPECT_NE(node->refuse_parameters({{"operations", "xor"}}), "");
}

TEST(Region_nodes, any_value_ends_in_a_region_or_a_message)
{
    constexpr float c_values[] = {0.0f, -1.0f, 1.0e-30f, 1.0e-7f, 1.0e-3f, 90.0f, 1.0e6f, 1.0e30f}; // a link gives no other number: an expression refuses it
    for (const char* const type : {"region_rectangle", "region_circle", "region_ellipse", "region_slot", "region_polygon", "region_offset", "region_fillet", "region_transform", "region_simplify"}) {
        const std::size_t pin_count = editor::make_geometry_graph_node(editor::test::get_empty_context(), type)->get_input_pins().size();
        for (std::size_t slot = 0; slot < pin_count; ++slot) {
            for (const float value : c_values) {
                Region_graph         test;
                Geometry_graph_node& node   = test.add(type);
                Geometry_graph_node& number = test.add("float", {{"value", value}});
                Geometry_graph_node& source = test.add("region_rectangle", {{"corner_radius", 0.1f}});
                const std::size_t    key    = node.get_input_pins()[slot].get_key();
                if (key != editor::Geometry_pin_key::float_value) {
                    continue;
                }
                test.link(number, node, slot);
                if (node.get_input_pins()[0].get_key() == editor::Geometry_pin_key::region) {
                    test.link(source, node, 0);
                }
                test.graph.evaluate();
                EXPECT_EQ(static_cast<bool>(node.get_output(0).get_region()), node.get_evaluation_problem().empty()) << type << " " << slot << " " << value;
            }
        }
    }
}

TEST(Region_nodes, a_profile_gives_a_region_in_either_direction)
{
    Region_graph         test;
    Geometry_graph_node& forward   = test.add("formula_profile", make_gear_rows(""));
    Geometry_graph_node& backward  = test.add("formula_profile", make_gear_rows("-"));
    Geometry_graph_node& gear      = test.add("region_from_profile", {{"edge_name", "teeth"}});
    Geometry_graph_node& mirrored  = test.add("region_from_profile", {{"edge_name", "teeth"}});
    Geometry_graph_node& bore      = test.add("region_circle", {{"radius", 0.25f}, {"edge_name", "bore"}});
    Geometry_graph_node& plate     = test.add("region_boolean", {{"operation", "difference"}});
    Geometry_graph_node& flipped   = test.add("region_transform", {{"mirror", "y"}});
    test.link(forward,  gear,     0);
    test.link(backward, mirrored, 0);
    test.link(gear,     plate,    0);
    test.link(bore,     plate,    1);
    test.link(gear,     flipped,  0);
    const Region_2d outline = test.run(gear);
    EXPECT_EQ(outline.get_points().size(), 256u);
    EXPECT_EQ(outline.get_loops().size(), 1u);
    EXPECT_GT(erhe::geometry::region_area(outline), c_pi * 0.81 * 0.99);
    EXPECT_LT(erhe::geometry::region_area(outline), c_pi);
    const Region_2d other = test.run(mirrored);
    EXPECT_EQ(erhe::geometry::region_twice_area(outline), erhe::geometry::region_twice_area(other));
    EXPECT_EQ(test.run(flipped), other); // the same gear, and a mirrored outline keeps its direction and names
    const Region_2d bored = test.run(plate);
    EXPECT_EQ(get_hole_count(bored), 1);
    EXPECT_EQ(get_names(bored), (std::vector<std::string>{"bore", "teeth"}));
}

TEST(Region_nodes, a_profile_that_crosses_itself_or_encloses_nothing)
{
    Region_graph         test;
    Geometry_graph_node& star    = test.add("formula_profile", {{"rows", {"cos(4 * pi * i / 5); sin(4 * pi * i / 5)"}}, {"count", 5}});
    Geometry_graph_node& filled  = test.add("region_from_profile");
    Geometry_graph_node& line    = test.add("formula_profile", {{"rows", {"i; 2 * i"}}, {"count", 5}});
    Geometry_graph_node& nothing = test.add("region_from_profile");
    Geometry_graph_node& pair    = test.add("profile", {{"rows", {{0.0f, 0.0f}, {1.0f, 0.0f}}}});
    Geometry_graph_node& short_  = test.add("region_from_profile");
    test.link(star, filled,  0);
    test.link(line, nothing, 0);
    test.link(pair, short_,  0);
    const Region_2d region = test.run(filled);
    EXPECT_EQ(region.get_loops().size(), 1u); // the middle, around which the star winds twice, is inside
    EXPECT_EQ(region.get_points().size(), 10u);
    EXPECT_EQ(test.run_refused(nothing), "the outline encloses no area");
    EXPECT_EQ(test.run_refused(short_), "The profile has 2 points; an outline takes 3 or more");
}

TEST(Region_nodes, booleans_keep_names_and_take_several_links)
{
    Region_graph         test;
    Geometry_graph_node& plate = test.add("region_rectangle", {{"size_x", 4.0f}, {"size_y", 2.0f}, {"edge_name", "rim"}});
    Geometry_graph_node& left  = test.add("region_rectangle", {{"size_x", 0.5f}, {"size_y", 0.5f}, {"edge_name", "left"}});
    Geometry_graph_node& moved = test.add("region_transform", {{"x", -1.0f}});
    Geometry_graph_node& right = test.add("region_rectangle", {{"size_x", 2.0f}, {"size_y", 0.5f}, {"edge_name", "right"}});
    Geometry_graph_node& out   = test.add("region_transform", {{"x", 2.0f}});
    Geometry_graph_node& both  = test.add("region_boolean");
    test.link(left,  moved, 0);
    test.link(right, out,   0);
    test.link(plate, both,  0);
    test.link(moved, both,  1);
    test.link(out,   both,  1);
    const std::pair<const char*, double> areas[] = {{"union", 8.5}, {"difference", 7.25}, {"intersection", 0.75}, {"xor", 7.75}};
    for (const auto& [operation, area] : areas) {
        both.read_parameters({{"operation", operation}});
        EXPECT_EQ(erhe::geometry::region_area(test.run(both)), area) << operation;
    }
    both.read_parameters({{"operation", "difference"}});
    const Region_2d cut = test.run(both);
    EXPECT_EQ(get_hole_count(cut), 1); // the right one is a notch
    EXPECT_EQ(get_names(cut), (std::vector<std::string>{"left", "right", "rim"}));
}

TEST(Region_nodes, a_boolean_without_one_input_passes_the_other)
{
    Region_graph         test;
    Geometry_graph_node& circle = test.add("region_circle");
    Geometry_graph_node& with_a = test.add("region_boolean", {{"operation", "intersection"}});
    Geometry_graph_node& with_b = test.add("region_boolean", {{"operation", "difference"}});
    Geometry_graph_node& wrong  = test.add("region_circle", {{"radius", 0.0f}});
    Geometry_graph_node& broken = test.add("region_boolean");
    test.link(circle, with_a, 0);
    test.link(circle, with_b, 1);
    test.link(circle, broken, 0);
    test.link(circle, broken, 1);
    test.link(wrong,  broken, 1);
    test.graph.evaluate();
    EXPECT_EQ(with_a.get_output(0), circle.get_output(0)); // the same region, not a copy
    EXPECT_EQ(with_b.get_output(0), circle.get_output(0));
    EXPECT_EQ(test.run_refused(broken), "The input b is linked to Region Circle, which gives no region"); // one link of two gives none
}

TEST(Region_nodes, a_result_with_nothing_left_is_a_value)
{
    Region_graph         test;
    Geometry_graph_node& inner  = test.add("region_circle", {{"radius", 0.25f}});
    Geometry_graph_node& outer  = test.add("region_circle", {{"radius", 0.5f}});
    Geometry_graph_node& cut    = test.add("region_boolean", {{"operation", "difference"}});
    Geometry_graph_node& shrunk = test.add("region_offset", {{"delta", -0.3f}});
    Geometry_graph_node& joined = test.add("region_boolean");
    test.link(inner,  cut,    0);
    test.link(outer,  cut,    1);
    test.link(inner,  shrunk, 0);
    test.link(cut,    joined, 0);
    test.link(outer,  joined, 1);
    EXPECT_TRUE(test.run(cut).is_empty());
    EXPECT_TRUE(test.run(shrunk).is_empty());
    EXPECT_EQ(test.run(joined), *outer.get_output(0).get_region());
    EXPECT_EQ(static_cast<editor::Shown_text_node&>(cut).get_shown().title, "= empty: no area is left");
    EXPECT_EQ(static_cast<editor::Shown_text_node&>(joined).get_shown().title.substr(0, 29), "= outlines 1, holes 0, points");
}

TEST(Region_nodes, a_failed_union_of_links_is_told_by_the_reader)
{
    Region_2d square;
    ASSERT_EQ(erhe::geometry::region_from_polyline({.points = {{0.0, 0.0}, {1.0, 0.0}, {1.0, 1.0}}}, square), Region_status::ok);
    const Geometry_payload region{.value = std::make_shared<const Region_2d>(square)};
    Geometry_payload       failed{.value = std::shared_ptr<const Region_2d>{}};
    failed.region_status = Region_status::self_intersection;
    for (const auto& [first, second] : {std::pair{region, failed}, std::pair{failed, region}}) {
        Geometry_payload sum = first;
        sum += second;
        sum += region;
        EXPECT_EQ(sum, failed); // no later link hides it
        EXPECT_TRUE(sum.has_value());
    }
    Region_graph         test;
    Geometry_graph_node& source = test.add(std::make_shared<Payload_node>(failed));
    Geometry_graph_node& good   = test.add("region_circle");
    Geometry_graph_node& both   = test.add("region_boolean");
    test.link(good,   both, 0);
    test.link(source, both, 1);
    test.link(good,   both, 1);
    EXPECT_EQ(test.run_refused(both), "The regions of the input b cannot be united: the result crosses itself after rounding");
}

TEST(Region_nodes, an_offset_grows_and_shrinks)
{
    Region_graph         test;
    Geometry_graph_node& square = test.add("region_rectangle", {{"size_x", 2.0f}, {"size_y", 2.0f}, {"edge_name", "rim"}});
    Geometry_graph_node& bore   = test.add("region_circle", {{"radius", 0.25f}, {"edge_name", "bore"}});
    Geometry_graph_node& plate  = test.add("region_boolean", {{"operation", "difference"}});
    Geometry_graph_node& offset = test.add("region_offset", {{"delta", 0.5f}});
    test.link(square, offset, 0);
    EXPECT_NEAR(erhe::geometry::region_area(test.run(offset)), 9.0, 1.0e-4);
    offset.read_parameters({{"join", "round"}});
    EXPECT_NEAR(erhe::geometry::region_area(test.run(offset)), 8.0 + (0.25 * c_pi), c_pi * c_chord_error);
    offset.read_parameters({{"join", "bevel"}});
    EXPECT_LT(erhe::geometry::region_area(test.run(offset)), 8.0 + (0.25 * c_pi));
    offset.read_parameters({{"delta", -0.5f}, {"join", "miter"}});
    EXPECT_NEAR(erhe::geometry::region_area(test.run(offset)), 1.0, 1.0e-4);
    EXPECT_EQ(get_names(*offset.get_output(0).get_region()), std::vector<std::string>{"rim"});
    offset.read_parameters({{"miter_limit", 0.5f}});
    EXPECT_EQ(test.run_refused(offset), "The miter limit is 0.5; it takes 1 or more");

    Geometry_graph_node& grown = test.add("region_offset", {{"delta", 0.1f}});
    test.link(square, plate, 0);
    test.link(bore,   plate, 1);
    test.link(plate,  grown, 0);
    const Region_2d ring = test.run(grown);
    EXPECT_EQ(get_hole_count(ring), 1);
    EXPECT_NEAR(erhe::geometry::region_area(ring), 4.84 - (c_pi * 0.0225), 0.005); // the hole shrinks
    EXPECT_EQ(get_names(ring), (std::vector<std::string>{"bore", "rim"}));
}

TEST(Region_nodes, a_fillet_warns_of_corners_it_kept)
{
    Region_graph         test;
    Geometry_graph_node& square = test.add("region_rectangle", {{"edge_name", "rim"}});
    Geometry_graph_node& wide   = test.add("region_rectangle", {{"size_x", 2.0f}, {"size_y", 0.25f}});
    Geometry_graph_node& cross  = test.add("region_boolean");
    Geometry_graph_node& fillet = test.add("region_fillet", {{"radius", 0.1f}});
    Geometry_graph_node& some   = test.add("region_fillet", {{"radius", 0.1f}, {"mode", "chamfer"}, {"corners", "concave"}});
    test.link(square, cross,  0);
    test.link(wide,   cross,  1);
    test.link(square, fillet, 0);
    test.link(cross,  some,   0);
    expect_curved_area(test.run(fillet), 1.0 - ((4.0 - c_pi) * 0.01), 0.2 * c_pi);
    fillet.read_parameters({{"mode", "chamfer"}});
    EXPECT_NEAR(erhe::geometry::region_area(test.run(fillet)), 1.0 - 0.02, 1.0e-5);
    EXPECT_NEAR(erhe::geometry::region_area(test.run(some)), 1.25 + 0.02, 1.0e-5); // the four inner corners alone
    fillet.read_parameters({{"radius", 0.75f}});
    test.graph.evaluate();
    EXPECT_EQ(fillet.get_warnings(), std::vector<std::string>{"4 corners stay sharp: their edges are too short for the radius"});
    EXPECT_EQ(fillet.get_evaluation_problem(), ""); // a warning, with the region
    EXPECT_EQ(erhe::geometry::region_area(*fillet.get_output(0).get_region()), 1.0);
    fillet.read_parameters({{"least_turn", 0.0f}});
    EXPECT_EQ(test.run_refused(fillet), "The least turn is 0 degrees; it takes more than 0 and up to 180");
    fillet.read_parameters({{"radius", 0.1f}, {"least_turn", 100.0f}});
    EXPECT_EQ(test.run(fillet), *square.get_output(0).get_region()); // its corners turn less
}

TEST(Region_nodes, a_transform_scales_then_turns_then_moves)
{
    Region_graph         test;
    Geometry_graph_node& triangle = test.add("profile", {{"rows", {{0.0f, 0.0f}, {1.0f, 0.0f}, {0.0f, 0.5f}}}});
    Geometry_graph_node& source   = test.add("region_from_profile", {{"edge_name", "side"}});
    Geometry_graph_node& moved    = test.add("region_transform", {{"x", 3.0f}, {"y", 1.0f}, {"rotation", 90.0f}, {"scale_x", 2.0f}, {"mirror", "x"}});
    test.link(triangle, source, 0);
    test.link(source,   moved,  0);
    const Region_2d region = test.run(moved);
    // (1, 0) -> (-2, 0) -> (0, -2) -> (3, -1), and (0, 0.5) -> (-0.5, 0) -> (2.5, 1)
    Region_2d expected;
    ASSERT_EQ(erhe::geometry::region_from_polyline({.points = {{3.0, 1.0}, {3.0, -1.0}, {2.5, 1.0}}, .edge_names = {"side", "side", "side"}}, expected), Region_status::ok);
    EXPECT_EQ(region, expected);
    moved.read_parameters({{"scale_y", 0.0f}});
    EXPECT_EQ(test.run_refused(moved), "The scale is 2, 0; it takes more than 0");
}

TEST(Region_nodes, simplify_drops_points_within_the_tolerance)
{
    Region_graph         test;
    Geometry_graph_node& circle = test.add("region_circle", {{"chord_error", 0.00001f}});
    Geometry_graph_node& simple = test.add("region_simplify", {{"tolerance", 0.01f}});
    test.link(circle, simple, 0);
    const Region_2d region = test.run(simple);
    EXPECT_LT(region.get_points().size(), circle.get_output(0).get_region()->get_points().size() / 4);
    EXPECT_NEAR(erhe::geometry::region_area(region), 0.25 * c_pi, 0.01 * c_pi);
}

TEST(Region_nodes, a_region_goes_through_a_group_and_a_switch)
{
    using editor::test::Group_builder;
    Group_builder     builder;
    const std::size_t outline = builder.add_node("group_input", {{"name", "outline"}, {"type", "region"}, {"order", 0}});
    const std::size_t hole    = builder.add_node("region_circle", {{"radius", 0.25f}, {"edge_name", "bore"}});
    const std::size_t cut     = builder.add_node("region_boolean", {{"operation", "difference"}});
    builder.add_link(outline, cut, 0);
    builder.add_link(hole,    cut, 1);
    builder.add_output("plate", "region", cut);
    const std::shared_ptr<editor::Group_node> group = std::make_shared<editor::Group_node>(editor::test::get_empty_context());
    group->set_embedded_group(builder.make("bored"));
    ASSERT_EQ(group->get_definition_error(), "");

    Region_graph         test;
    Geometry_graph_node& square = test.add("region_rectangle", {{"edge_name", "rim"}});
    Geometry_graph_node& choice = test.add("switch_region", {{"index", 1}});
    test.add(group);
    test.link(square, *group, 0);
    test.link(square, choice, 1);
    test.link(*group, choice, 2);
    const Region_2d plate = test.run(choice);
    EXPECT_EQ(get_hole_count(plate), 1);
    EXPECT_EQ(get_names(plate), (std::vector<std::string>{"bore", "rim"}));
    EXPECT_EQ(choice.get_output(0), group->get_output(0)); // shared
    choice.read_parameters({{"index", 0}});
    test.graph.evaluate();
    EXPECT_EQ(choice.get_output(0), square.get_output(0));
    EXPECT_TRUE(choice.get_output(0).is_intermediate());
    square.release_intermediates();
    EXPECT_TRUE(square.has_released_output());
    EXPECT_FALSE(square.get_output(0).has_value());
}

TEST(Region_nodes, the_preview_mesh_has_two_sides)
{
    Region_graph         test;
    Geometry_graph_node& square = test.add("region_rectangle");
    Geometry_graph_node& bore   = test.add("region_circle", {{"radius", 0.25f}});
    Geometry_graph_node& plate  = test.add("region_boolean", {{"operation", "difference"}});
    test.link(square, plate, 0);
    test.link(bore,   plate, 1);
    const Region_2d                           region = test.run(plate);
    std::shared_ptr<erhe::geometry::Geometry> geometry;
    ASSERT_EQ(editor::make_region_geometry(region, geometry), Region_status::ok);
    const GEO::Mesh& mesh = geometry->get_mesh();
    EXPECT_EQ(mesh.vertices.nb(), 2 * region.get_points().size());
    double front = 0.0;
    double back  = 0.0;
    for (const GEO::index_t facet : mesh.facets) {
        const GEO::vec3f a      = erhe::geometry::get_pointf(mesh.vertices, mesh.facets.vertex(facet, 0));
        const GEO::vec3f b      = erhe::geometry::get_pointf(mesh.vertices, mesh.facets.vertex(facet, 1));
        const GEO::vec3f c      = erhe::geometry::get_pointf(mesh.vertices, mesh.facets.vertex(facet, 2));
        const double     area_z = 0.5 * static_cast<double>(((b.x - a.x) * (c.y - a.y)) - ((b.y - a.y) * (c.x - a.x)));
        ((area_z > 0.0) ? front : back) += area_z;
    }
    EXPECT_NEAR(front, erhe::geometry::region_area(region), 1.0e-5);
    EXPECT_NEAR(back, -front, 1.0e-5);
}
