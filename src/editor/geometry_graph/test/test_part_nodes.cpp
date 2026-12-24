#include "geometry_graph/test/group_instance.hpp"

#include "geometry_graph/geometry_graph_node.hpp"
#include "geometry_graph/geometry_graph_node_factory.hpp"
#include "level/kit_blocks.hpp"
#include "level/kit_frame.hpp"
#include "level/kit_geometry.hpp"
#include "level/kit_mesh_builder.hpp"
#include "level/kit_part_blocks.hpp"
#include "level/kit_part_list.hpp"
#include "level/kit_profile.hpp"
#include "level/kit_ring_wall.hpp"
#include "level/kit_shape_checks.hpp"
#include "level/test/kit_mesh_bits.hpp"

#include "erhe_geometry/geometry.hpp"
#include "erhe_graph/link.hpp"
#include "erhe_graph/pin.hpp"

#include <geogram/mesh/mesh.h>
#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <array>
#include <cmath>
#include <functional>
#include <limits>
#include <numbers>
#include <optional>
#include <random>
#include <string_view>
#include <tuple>
#include <utility>

namespace {

using editor::Geometry_graph;
using editor::Geometry_graph_node;
using editor::Kit_frame;
using editor::Kit_mesh_builder;
using Bits = std::vector<uint32_t>;

constexpr std::size_t c_low_x         = 1;
constexpr std::size_t c_texture_frame = 7;

class Part_graph
{
public:
    ~Part_graph() noexcept
    {
        for (const std::shared_ptr<Geometry_graph_node>& node : m_nodes) {
            graph.unregister_node(node.get());
        }
    }

    auto add(const std::string& type, const nlohmann::json& parameters = nlohmann::json::object()) -> Geometry_graph_node&
    {
        const std::shared_ptr<Geometry_graph_node> node = editor::make_geometry_graph_node(editor::test::get_empty_context(), type);
        node->read_parameters(parameters);
        m_nodes.push_back(node);
        graph.register_node(node.get());
        return *node;
    }

    void connect(Geometry_graph_node& source, Geometry_graph_node& sink, const std::size_t slot)
    {
        ASSERT_NE(graph.connect(&source.get_output_pins().at(0), &sink.get_input_pins().at(slot)), nullptr);
    }

    Geometry_graph graph;

private:
    std::vector<std::shared_ptr<Geometry_graph_node>> m_nodes;
};

[[nodiscard]] auto get_bits(const Geometry_graph_node& node) -> Bits
{
    const std::shared_ptr<erhe::geometry::Geometry> geometry = node.get_output(0).get_geometry();
    return geometry ? editor::kit_test::get_mesh_bits(geometry->get_mesh()) : Bits{};
}

[[nodiscard]] auto build(const std::function<void(Kit_mesh_builder& builder)>& add) -> Bits
{
    Kit_mesh_builder builder;
    add(builder);
    erhe::geometry::Geometry geometry{"expected"};
    builder.write(geometry.get_mesh());
    editor::set_crease_corner_normals(geometry, editor::c_kit_default_hard_edge_degrees);
    return editor::kit_test::get_mesh_bits(geometry.get_mesh());
}

const nlohmann::json c_corners{{"lo", {-0.3f, 0.1f, -0.7f}}, {"hi", {0.9f, 1.3f, 0.2f}}};
const glm::vec3      c_lo{-0.3f, 0.1f, -0.7f};
const glm::vec3      c_hi{ 0.9f, 1.3f,  0.2f};

} // anonymous namespace

// The call of the generator of basic.block (Kit_part_list.a_box_writes_the_mesh_of_basic_block has the generator itself).
TEST(Geometry_graph_parts, a_box_of_linked_lengths_makes_the_block)
{
    constexpr int multiply = 2;
    for (const glm::vec3 size : {glm::vec3{1.0f, 1.0f, 1.0f}, glm::vec3{1.37f, 2.713f, 0.619f}, glm::vec3{0.1f, 8.0f, 7.3f}}) {
        Part_graph           test;
        Geometry_graph_node& width      = test.add("float", {{"value", size.x}});
        Geometry_graph_node& height     = test.add("float", {{"value", size.y}});
        Geometry_graph_node& depth      = test.add("float", {{"value", size.z}});
        Geometry_graph_node& box        = test.add("box",   {{"lo", {9.0f, 0.0f, 9.0f}}});
        Geometry_graph_node& mesh       = test.add("part_to_geometry");
        std::size_t          slot       = c_low_x;
        for (const float factor : {-0.5f, 0.5f}) {
            Geometry_graph_node& x = test.add("math", {{"operation", multiply}, {"b", factor}});
            Geometry_graph_node& z = test.add("math", {{"operation", multiply}, {"b", factor}});
            test.connect(width, x, 0);
            test.connect(depth, z, 0);
            test.connect(x, box, slot);
            test.connect(z, box, slot + 2);
            slot += 3;
        }
        test.connect(height, box, 5);
        test.connect(box, mesh, 0);
        test.graph.evaluate();
        const float half_x = 0.5f * size.x;
        const float half_z = 0.5f * size.z;
        EXPECT_EQ(get_bits(mesh), build([&](Kit_mesh_builder& builder) {
            builder.add_box(Kit_frame{}, glm::vec3{-half_x, 0.0f, -half_z}, glm::vec3{half_x, size.y, half_z});
        }));
        EXPECT_TRUE(mesh.get_output(0).get_geometry()->has_edge_connectivity());
    }
}

TEST(Geometry_graph_parts, a_box_takes_the_frames_and_the_whole_map)
{
    nlohmann::json parameters = c_corners;
    parameters.update({{"map_mode", "along"}, {"map_axis", "z"}, {"longest_ratio", 3.0f}, {"offset", {0.25f, 0.75f}}, {"quarter_turns", 3}, {"slot", 4}});
    Part_graph           test;
    Geometry_graph_node& frame   = test.add("frame", {{"form", 1}, {"origin", {0.3f, 0.7f, -1.1f}}, {"direction", {0.8f, 0.0f, 0.6f}}});
    Geometry_graph_node& texture = test.add("frame", {{"form", 2}, {"origin", {0.2f, 0.4f, 0.6f}}, {"lean_x", 0.1f}});
    Geometry_graph_node& box     = test.add("box", parameters);
    Geometry_graph_node& mesh    = test.add("part_to_geometry");
    test.connect(frame,   box,  0);
    test.connect(texture, box,  c_texture_frame);
    test.connect(box,     mesh, 0);
    test.graph.evaluate();
    const Kit_frame turned  = editor::make_kit_frame_turned (glm::vec3{0.3f, 0.7f, -1.1f}, glm::vec3{0.8f, 0.0f, 0.6f});
    const Kit_frame leaning = editor::make_kit_frame_leaning(glm::vec3{0.2f, 0.4f, 0.6f}, glm::vec2{0.1f, 0.0f});
    EXPECT_EQ(get_bits(mesh), build([&](Kit_mesh_builder& builder) {
        builder.set_slot(4);
        builder.add_box(
            turned, c_lo, c_hi,
            editor::Kit_box_map{
                .mode          = editor::Kit_box_map_mode::along,
                .axis          = editor::Kit_axis::z,
                .longest_ratio = 3.0f,
                .texture_frame = editor::Kit_texture_frame{.origin = leaning.origin, .x_axis = leaning.x, .up_axis = leaning.y},
                .offset        = glm::vec2{0.25f, 0.75f},
                .quarter_turns = 3
            }
        );
    }));
    nlohmann::json written;
    box.write_parameters(written);
    Geometry_graph_node& copy = test.add("box", written);
    nlohmann::json written_again;
    copy.write_parameters(written_again);
    EXPECT_EQ(written_again, written);
    EXPECT_EQ(written["slot"], 4);
}

TEST(Geometry_graph_parts, a_map_in_the_piece_runs_on_over_the_copies)
{
    const auto box_at = [](Kit_mesh_builder& builder, const glm::vec3& origin, const std::optional<editor::Kit_texture_frame>& texture_frame) {
        builder.add_box(Kit_frame{.origin = origin}, c_lo, c_hi, editor::Kit_box_map{.texture_frame = texture_frame});
    };
    for (const bool has_frame : {false, true}) {
        for (const char* const space : {"part", "piece"}) {
            nlohmann::json parameters = c_corners;
            parameters["map_space"] = space;
            Part_graph           test;
            Geometry_graph_node& texture = test.add("frame", {{"origin", {0.2f, 0.4f, 0.6f}}});
            Geometry_graph_node& step    = test.add("frame", {{"origin", {0.0f, 1.5f, 0.0f}}});
            Geometry_graph_node& box     = test.add("box", parameters);
            Geometry_graph_node& repeat  = test.add("repeat_part", {{"count", 2}});
            Geometry_graph_node& mesh    = test.add("part_to_geometry");
            if (has_frame) {
                test.connect(texture, box, c_texture_frame);
            }
            test.connect(box,    repeat, 0);
            test.connect(step,   repeat, 2);
            test.connect(repeat, mesh,   0);
            test.graph.evaluate();
            const glm::vec3 first = has_frame ? glm::vec3{0.2f, 0.4f, 0.6f} : glm::vec3{0.0f};
            const bool      moves = std::string_view{space} == "part";
            EXPECT_EQ(get_bits(mesh), build([&](Kit_mesh_builder& builder) {
                for (const float y : {0.0f, 1.5f}) {
                    box_at(builder, glm::vec3{0.0f, y, 0.0f}, editor::Kit_texture_frame{.origin = first + glm::vec3{0.0f, moves ? y : 0.0f, 0.0f}});
                }
            })) << space << has_frame;
        }
    }
}

TEST(Geometry_graph_parts, a_prism_takes_its_inputs_and_its_constants)
{
    for (const editor::Kit_lathe_phase phase : {editor::Kit_lathe_phase::point, editor::Kit_lathe_phase::side}) {
        const nlohmann::json parameters{{"segments", 7}, {"radius", 0.4f}, {"low_y", 1.7f}, {"high_y", 0.2f}, {"phase", c_str(phase)}, {"slot", 2}};
        Part_graph           test;
        Geometry_graph_node& frame    = test.add("frame", {{"form", 1}, {"origin", {0.3f, 0.7f, -1.1f}}, {"direction", {0.8f, 0.0f, 0.6f}}});
        Geometry_graph_node& segments = test.add("integer", {{"value", 11}});
        Geometry_graph_node& alone    = test.add("prism", parameters);
        Geometry_graph_node& linked   = test.add("prism", parameters);
        Geometry_graph_node& meshes   = test.add("part_to_geometry");
        test.connect(frame,    linked, 0);
        test.connect(segments, linked, 1);
        test.connect(alone,    meshes, 0);
        test.connect(linked,   meshes, 0);
        test.graph.evaluate();
        const Kit_frame turned = editor::make_kit_frame_turned(glm::vec3{0.3f, 0.7f, -1.1f}, glm::vec3{0.8f, 0.0f, 0.6f});
        EXPECT_EQ(get_bits(meshes), build([&](Kit_mesh_builder& builder) {
            builder.set_slot(2);
            static_cast<void>(editor::add_prism(builder, Kit_frame{}, 7,  0.4f, 0.2f, 1.7f, phase));
            static_cast<void>(editor::add_prism(builder, turned,      11, 0.4f, 0.2f, 1.7f, phase));
        }));
        nlohmann::json written;
        alone.write_parameters(written);
        EXPECT_EQ(written, parameters);
    }
    Part_graph test;
    for (const nlohmann::json& parameters : {nlohmann::json{{"radius", 0.0f}}, nlohmann::json{{"high_y", 0.0f}}}) {
        Geometry_graph_node& node = test.add("prism", parameters);
        test.graph.evaluate();
        EXPECT_EQ(node.get_output(0).get_part()->get_part_count(), 0u);
        EXPECT_EQ(node.get_warnings().size(), 1u);
    }
    Geometry_graph_node& node    = test.add("prism");
    Geometry_graph_node& too_few = test.add("integer", {{"value", 2}});
    test.connect(too_few, node, 1);
    test.graph.evaluate();
    EXPECT_EQ(node.get_warnings(), std::vector<std::string>{"The prism has 2 sides; it takes 3 to 256"});
    EXPECT_FALSE(node.refuse_parameters({{"segments", 2}}).empty());
}

TEST(Geometry_graph_parts, a_lathe_turns_the_joined_profiles)
{
    const nlohmann::json parameters{{"segments", 7}, {"phase", "side"}, {"bottom", "polygon"}, {"top", "point"}, {"bottom_y", 0.0f}, {"top_y", 2.5f}, {"slot", 2}};
    Part_graph           test;
    Geometry_graph_node& frame    = test.add("frame", {{"form", 1}, {"origin", {0.3f, 0.7f, -1.1f}}, {"direction", {0.8f, 0.0f, 0.6f}}});
    Geometry_graph_node& three    = test.add("float", {{"value", 3.0f}});
    Geometry_graph_node& foot     = test.add("profile", {{"rows", {{0.5f, 0.0f}, {0.4f, 0.25f}}}, {"scale", {1.0f, 2.0f}}, {"offset", {0.0f, 0.0f}}});
    Geometry_graph_node& neck     = test.add("profile", {{"rows", {{0.1f, 0.0f}, {0.05f, 1.0f}}}, {"offset", {0.0f, 1.0f}}});
    Geometry_graph_node& plan     = test.add("profile", {{"rows", {{1.0f, -1.0f}, {-1.0f, -1.0f}, {-1.0f, 1.0f}, {1.0f, 1.0f}}}});
    Geometry_graph_node& round    = test.add("lathe", parameters);
    Geometry_graph_node& square   = test.add("lathe");
    Geometry_graph_node& meshes   = test.add("part_to_geometry");
    test.connect(foot,   neck,   0);
    test.connect(three,  neck,   1);
    test.connect(frame,  round,  0);
    test.connect(neck,   round,  1);
    test.connect(neck,   square, 1);
    test.connect(plan,   square, 2);
    test.connect(round,  meshes, 0);
    test.connect(square, meshes, 0);
    test.graph.evaluate();
    const Kit_frame turned = editor::make_kit_frame_turned(glm::vec3{0.3f, 0.7f, -1.1f}, glm::vec3{0.8f, 0.0f, 0.6f});
    EXPECT_EQ(get_bits(meshes), build([&](Kit_mesh_builder& builder) {
        const std::array<editor::Kit_lathe_ring, 4> rings{{{0.5f, 0.0f}, {0.4f, 0.5f}, {3.0f * 0.1f, 1.0f}, {3.0f * 0.05f, 2.0f}}};
        const std::array<glm::vec2, 4>              outline{{{1.0f, -1.0f}, {-1.0f, -1.0f}, {-1.0f, 1.0f}, {1.0f, 1.0f}}};
        builder.set_slot(2);
        static_cast<void>(editor::add_lathe(
            builder, turned,
            editor::Kit_lathe{.rings = rings, .segments = 7, .phase = editor::Kit_lathe_phase::side, .top = editor::Kit_lathe_cap::point, .top_y = 2.5f}
        ));
        builder.set_slot(0);
        static_cast<void>(editor::add_lathe(builder, Kit_frame{}, editor::Kit_lathe{.rings = rings, .plan = outline}));
    }));
    nlohmann::json written;
    round.write_parameters(written);
    EXPECT_EQ(written, parameters);
    written.clear();
    foot.write_parameters(written);
    EXPECT_TRUE(foot.refuse_parameters(written).empty());
    EXPECT_EQ(written["rows"].size(), 2u);
}

TEST(Geometry_graph_parts, a_lathe_scales_each_point_around)
{
    Part_graph           test;
    Geometry_graph_node& profile = test.add("profile", {{"rows", {{0.5f, 0.0f}, {0.4f, 1.0f}}}});
    Geometry_graph_node& scales  = test.add("profile", {{"rows", {{1.0f, 0.0f}, {0.8f, 0.0f}, {1.2f, 0.0f}, {0.8f, 0.0f}, {0.8f, 0.0f}}}}); // equal ones are allowed
    Geometry_graph_node& lathe   = test.add("lathe", {{"segments", 5}});
    Geometry_graph_node& meshes  = test.add("part_to_geometry");
    test.connect(profile, lathe,  1);
    test.connect(scales,  lathe,  6);
    test.connect(lathe,   meshes, 0);
    test.graph.evaluate();
    EXPECT_EQ(get_bits(meshes), build([&](Kit_mesh_builder& builder) {
        const std::array<editor::Kit_lathe_ring, 2> rings{{{0.5f, 0.0f}, {0.4f, 1.0f}}};
        const std::array<float, 5>                  shares{1.0f, 0.8f, 1.2f, 0.8f, 0.8f};
        static_cast<void>(editor::add_lathe(builder, Kit_frame{}, editor::Kit_lathe{.rings = rings, .segments = 5, .point_scales = shares}));
    }));
    for (const auto& [rows, message] : {
        std::pair<nlohmann::json, const char*>{{{1.0f, 0.0f}, {1.0f, 0.0f}},                                           "There are 2 point scales for 5 points around"},
        std::pair<nlohmann::json, const char*>{{{1.0f, 0.0f}, {1.0f, 0.0f}, {0.0f, 0.0f}, {1.0f, 0.0f}, {1.0f, 0.0f}}, "A point scale is not above 0"}
    }) {
        Part_graph           refused;
        Geometry_graph_node& turned = refused.add("lathe", {{"segments", 5}});
        refused.connect(refused.add("profile", {{"rows", {{0.5f, 0.0f}, {0.4f, 1.0f}}}}), turned, 1);
        refused.connect(refused.add("profile", {{"rows", rows}}), turned, 6);
        refused.graph.evaluate();
        EXPECT_EQ(turned.get_warnings(), std::vector<std::string>{message});
    }
}

TEST(Geometry_graph_parts, a_profile_that_makes_no_solid_is_refused)
{
    class Case
    {
    public:
        nlohmann::json rows;
        nlohmann::json plan;
        nlohmann::json lathe;
        const char*    message;
    };
    const nlohmann::json none     = nlohmann::json::array();
    const nlohmann::json straight = {{1.0f, 0.0f}, {1.0f, 1.0f}};
    const nlohmann::json plain    = nlohmann::json::object();
    for (const Case& entry : {
        Case{none,                                               none, plain, "The lathe has no profile"},
        Case{{{0.0f, 0.0f}, {1.0f, 1.0f}},                       none, plain, "The point 1 of the profile has no radius"},
        Case{{{1.0f, 0.0f}, {1.0f, 1.0f}, {1.0f, 1.000005f}},    none, plain, "The points 2 and 3 of the profile are one"},
        Case{{{1.0f, 1.0f}, {1.0f, 0.0f}},                       none, plain, "The profile encloses nothing or runs the wrong way"},
        Case{{{1.0f, 1.0f}},                                     none, plain, "The profile encloses nothing or runs the wrong way"},
        Case{straight, {{1.0f, 1.0f}, {-1.0f, -1.0f}},                plain, "The plan has 2 points"},
        Case{straight, {{1.0f, 1.0f}, {-1.0f, 1.0f}, {-1.0f, -1.0f}}, plain, "The plan runs clockwise"},
        Case{straight,                                           none, {{"segments", 4}, {"top", "point"}, {"top_y", 5.0f}}, ""},
        Case{{{1.0f, 0.0f}, {1.0f, 1.0f}, {0.5f, 1.0f}, {0.5f, 0.0f}}, none, {{"bottom", "loop"}}, ""}
    }) {
        Part_graph           test;
        Geometry_graph_node& profile = test.add("profile", {{"rows", entry.rows}});
        Geometry_graph_node& lathe   = test.add("lathe", entry.lathe);
        test.connect(profile, lathe, 1);
        if (!entry.plan.empty()) {
            test.connect(test.add("profile", {{"rows", entry.plan}}), lathe, 2);
        }
        test.graph.evaluate();
        const std::vector<std::string> warnings = lathe.get_warnings();
        if (std::string_view{entry.message}.empty()) {
            EXPECT_TRUE(warnings.empty()) << warnings.front();
            EXPECT_EQ(lathe.get_output(0).get_part()->get_part_count(), 1u);
        } else {
            ASSERT_EQ(warnings.size(), 1u) << entry.message;
            EXPECT_NE(warnings.front().find(entry.message), std::string::npos) << warnings.front();
            EXPECT_EQ(lathe.get_output(0).get_part()->get_part_count(), 0u);
        }
    }
    Part_graph           test;
    nlohmann::json       rows    = nlohmann::json::array();
    for (int i = 0; i < 200; ++i) {
        rows.push_back({1.0f, static_cast<float>(i)});
    }
    Geometry_graph_node& first   = test.add("profile", {{"rows", rows}});
    Geometry_graph_node& second  = test.add("profile", {{"rows", rows}});
    Geometry_graph_node& chosen  = test.add("switch_profile", {{"index", 1}});
    test.connect(first,  second, 0);
    test.connect(first,  chosen, 1);
    test.connect(second, chosen, 2);
    test.graph.evaluate();
    EXPECT_EQ(second.get_evaluation_problem(), "400 points; a profile takes at most 256");
    EXPECT_FALSE(second.get_output(0).has_value());
    chosen.read_parameters({{"index", 0}});
    test.graph.evaluate();
    EXPECT_EQ(chosen.get_output(0), first.get_output(0));
    EXPECT_FALSE(first.refuse_parameters({{"rows", {{1.0f}}}}).empty());
}

// The call of generate_quay_wall(): a concave outline toward +X, its convex pieces stated.
TEST(Geometry_graph_parts, an_extrusion_takes_an_outline_with_its_pieces)
{
    const nlohmann::json outline_rows{"-1; 0", "0.5; 0", "0.5; 1", "0; 1", "0; 2", "-1; 2"}; // (x, y), counter-clockwise from +Z
    const std::vector<std::vector<uint32_t>> pieces{{0, 1, 2, 3}, {0, 3, 4, 5}};
    const nlohmann::json                     parameters{{"axis", "z"}, {"front", 0.75f}, {"back", -0.25f}, {"map", "along"}, {"pieces", pieces}, {"slot", 1}, {"front_slot", 3}};
    Part_graph           test;
    Geometry_graph_node& outline = test.add("formula_profile", {{"rows", outline_rows}});
    Geometry_graph_node& plain   = test.add("extrusion", parameters);
    Geometry_graph_node& meshes  = test.add("part_to_geometry");
    test.connect(outline, plain,  1);
    test.connect(plain,   meshes, 0);
    test.graph.evaluate();
    EXPECT_EQ(plain.get_warnings(), std::vector<std::string>{});
    EXPECT_EQ(plain.get_output(0).get_part()->get_slot_count(), 4u);
    const std::vector<glm::vec3> front{{-1.0f, 0.0f, 0.75f}, {0.5f, 0.0f, 0.75f}, {0.5f, 1.0f, 0.75f}, {0.0f, 1.0f, 0.75f}, {0.0f, 2.0f, 0.75f}, {-1.0f, 2.0f, 0.75f}};
    const std::array<uint32_t, 2> end_slots{1, 3};
    EXPECT_EQ(get_bits(meshes), build([&](Kit_mesh_builder& builder) {
        builder.set_slot(1);
        static_cast<void>(editor::add_extrusion(builder, editor::Kit_extrusion{
            .outline = front, .depth = glm::vec3{0.0f, 0.0f, -1.0f}, .cap_pieces = pieces, .map = editor::Kit_extrusion_map::along, .end_slots = end_slots
        }));
    }));
}

// The points are (z, y) for X, (x, z) for Y and (x, y) for Z, and the front faces away from the back.
TEST(Geometry_graph_parts, an_extrusion_runs_along_each_axis_both_ways)
{
    class Case
    {
    public:
        const char*                     axis;
        std::array<const char*, 3>      rows;
        float                           front;
        float                           back;
        std::array<glm::vec3, 3>        points;
        glm::vec3                       apex; // of the point (0.5, 0.25)
    };
    for (const Case& entry : {
        Case{"x", {"1; 0", "0; 0", "0; 2"},  3.0f, -1.0f, {{{ 3, 0, 1}, { 3, 0, 0}, { 3, 2, 0}}}, {-1.0f, 0.25f, 0.5f}},
        Case{"x", {"0; 2", "0; 0", "1; 0"}, -1.0f,  3.0f, {{{-1, 2, 0}, {-1, 0, 0}, {-1, 0, 1}}}, { 3.0f, 0.25f, 0.5f}},
        Case{"y", {"1; 0", "0; 0", "0; 2"},  3.0f, -1.0f, {{{ 1, 3, 0}, { 0, 3, 0}, { 0, 3, 2}}}, { 0.5f, -1.0f, 0.25f}},
        Case{"y", {"0; 2", "0; 0", "1; 0"}, -1.0f,  3.0f, {{{ 0, -1, 2}, { 0, -1, 0}, { 1, -1, 0}}}, { 0.5f, 3.0f, 0.25f}},
        Case{"z", {"0; 2", "0; 0", "1; 0"},  3.0f, -1.0f, {{{ 0, 2, 3}, { 0, 0, 3}, { 1, 0, 3}}}, { 0.5f, 0.25f, -1.0f}},
        Case{"z", {"1; 0", "0; 0", "0; 2"}, -1.0f,  3.0f, {{{ 1, 0, -1}, { 0, 0, -1}, { 0, 2, -1}}}, { 0.5f, 0.25f, 3.0f}}
    }) {
        const glm::vec3 depth = (entry.back - entry.front) * glm::vec3{entry.axis[0] == 'x', entry.axis[0] == 'y', entry.axis[0] == 'z'};
        for (const bool is_point : {false, true}) {
            Part_graph           test;
            Geometry_graph_node& outline = test.add("formula_profile", {{"rows", entry.rows}});
            Geometry_graph_node& front   = test.add("float", {{"value", entry.front}});
            Geometry_graph_node& part    = test.add("extrusion", {{"axis", entry.axis}, {"back", entry.back}, {"end", is_point ? "point" : "flat"}, {"point", {0.5f, 0.25f}}});
            Geometry_graph_node& meshes  = test.add("part_to_geometry");
            test.connect(outline, part,   1);
            test.connect(front,   part,   2);
            test.connect(part,    meshes, 0);
            test.graph.evaluate();
            EXPECT_EQ(part.get_warnings(), std::vector<std::string>{}) << entry.axis << entry.front;
            EXPECT_EQ(get_bits(meshes), build([&](Kit_mesh_builder& builder) {
                editor::Kit_extrusion extrusion{.outline = entry.points, .depth = depth};
                if (is_point) {
                    extrusion.apex = entry.apex;
                }
                static_cast<void>(editor::add_extrusion(builder, extrusion));
            })) << entry.axis << entry.front << is_point;
        }
    }
}

TEST(Geometry_graph_parts, an_outline_that_makes_no_solid_is_refused)
{
    class Case
    {
    public:
        nlohmann::json rows;
        nlohmann::json extrusion;
        const char*    message;
    };
    const nlohmann::json square = {"0; 0", "1; 0", "1; 1", "0; 1"};
    const nlohmann::json corner = {"0; 0", "2; 0", "2; 1", "1; 1", "1; 2", "0; 2"};
    const nlohmann::json plain  = nlohmann::json::object();
    for (const Case& entry : {
        Case{square,                             plain,                                          ""},
        Case{nlohmann::json{"0; 0", "1; 0"},     plain,                                          "The outline has 2 points; it takes 3 or more"},
        Case{{"0; 0", "1; 0", "1; 0.000001"},    plain,                                          "The points 2 and 3 of the outline are one"},
        Case{square,                             {{"front", 1.0f}, {"back", 1.0f}},              "The extrusion has no depth"},
        Case{square,                             {{"front", 0.0f}, {"back", 1.0f}},              "The outline runs clockwise seen from its front"},
        Case{square,                             {{"axis", "x"}},                                "The outline runs clockwise seen from its front"},
        Case{corner,                             plain,                                          "The outline is concave: state its convex pieces"},
        Case{corner,                             {{"pieces", {{0, 1, 2, 3}, {0, 3, 4, 5}}}},     ""},
        Case{corner,                             {{"pieces", {{0, 1, 2, 3}, {0, 3, 4, 6}}}},     "The piece 2 has the point 6 of 6"},
        Case{corner,                             {{"pieces", {{0, 1, 2, 3}, {0, 5, 4, 3}}}},     "The piece 2 is no convex polygon"},
        Case{corner,                             {{"pieces", {{0, 1, 2, 3}}}},                   "The pieces do not cover the outline once"}
    }) {
        Part_graph           test;
        Geometry_graph_node& part = test.add("extrusion", entry.extrusion);
        test.connect(test.add("formula_profile", {{"rows", entry.rows}}), part, 1);
        test.graph.evaluate();
        const std::vector<std::string> warnings = part.get_warnings();
        if (std::string_view{entry.message}.empty()) {
            EXPECT_TRUE(warnings.empty()) << warnings.front();
            EXPECT_EQ(part.get_output(0).get_part()->get_part_count(), 1u);
        } else {
            ASSERT_EQ(warnings.size(), 1u) << entry.message;
            EXPECT_NE(warnings.front().find(entry.message), std::string::npos) << warnings.front();
            EXPECT_EQ(part.get_output(0).get_part()->get_part_count(), 0u);
        }
    }
    Part_graph           test;
    Geometry_graph_node& alone = test.add("extrusion");
    test.graph.evaluate();
    EXPECT_EQ(alone.get_warnings(), std::vector<std::string>{"The extrusion has no outline"});
    for (const nlohmann::json& bad : {nlohmann::json{{"axis", "w"}}, nlohmann::json{{"pieces", {{0, -1, 2}}}}, nlohmann::json{{"pieces", {3}}}, nlohmann::json{{"front_slot", 16}}, nlohmann::json{{"depth", 1}}}) {
        EXPECT_FALSE(alone.refuse_parameters(bad).empty()) << bad;
    }
}

// The call of add_spandrel_wall(), a wall between a polyline and a level line, for any count of its points.
TEST(Geometry_graph_parts, the_pieces_of_an_extrusion_may_repeat_by_formulas)
{
    const nlohmann::json pieces_by_formula{{"n-2-i", "n-1-i", "i", "i+1"}};
    for (const uint32_t count : {2u, 3u, 7u}) {
        Part_graph           test;
        Geometry_graph_node& repeats   = test.add("integer", {{"value", count - 1}});
        Geometry_graph_node& upper     = test.add("formula_profile", {{"count", count}, {"rows", {"0 - i; 2"}}});
        Geometry_graph_node& outline   = test.add("formula_profile", {{"count", count}, {"rows", {"i + 1 - n; 0.5 * ((n - 1 - i) % 2)"}}});
        Geometry_graph_node& extrusion = test.add("extrusion", {{"axis", "z"}, {"front", 0.25f}, {"back", -0.25f}, {"map", "along"}, {"pieces", pieces_by_formula}});
        Geometry_graph_node& meshes    = test.add("part_to_geometry");
        test.connect(upper,     outline,   0);
        test.connect(outline,   extrusion, 1);
        test.connect(repeats,   extrusion, 6);
        test.connect(extrusion, meshes,    0);
        test.graph.evaluate();
        EXPECT_EQ(extrusion.get_warnings(), std::vector<std::string>{});
        std::vector<glm::vec3>             points;
        std::vector<std::vector<uint32_t>> pieces;
        for (uint32_t i = 0; i < count; ++i) { // negated as an int: GCC compiles 0.0f - float(i) to -float(i), which is -0 for 0
            points.push_back(glm::vec3{static_cast<float>(-static_cast<int>(i)), 2.0f, 0.25f});
        }
        for (uint32_t i = count; i-- > 0; ) {
            points.push_back(glm::vec3{static_cast<float>(-static_cast<int>(i)), 0.5f * static_cast<float>(i % 2), 0.25f});
        }
        for (uint32_t i = 0; (i + 1) < count; ++i) {
            pieces.push_back({(2 * count) - 2 - i, (2 * count) - 1 - i, i, i + 1});
        }
        EXPECT_EQ(get_bits(meshes), build([&](Kit_mesh_builder& builder) {
            static_cast<void>(editor::add_extrusion(builder, editor::Kit_extrusion{
                .outline = points, .depth = glm::vec3{0.0f, 0.0f, -0.5f}, .cap_pieces = pieces, .map = editor::Kit_extrusion_map::along
            }));
        }));
        nlohmann::json written = nlohmann::json::object();
        extrusion.write_parameters(written);
        EXPECT_EQ(written["pieces"], pieces_by_formula);
        extrusion.read_parameters({{"pieces", {{0, "n", 1}}}, {"piece_count", 1}});
        test.graph.evaluate();
        ASSERT_EQ(extrusion.get_warnings().size(), 1u);
        EXPECT_TRUE(extrusion.get_warnings().front().starts_with("The piece 1 has the point ")) << extrusion.get_warnings().front();
    }
    Part_graph           test;
    Geometry_graph_node& alone = test.add("extrusion");
    for (const char* const bad : {"i i", "i,n", "k", "i +", ""}) {
        EXPECT_FALSE(alone.refuse_parameters({{"pieces", {{0, 1, bad}}}}).empty()) << bad;
    }
    EXPECT_EQ(alone.refuse_parameters({{"pieces", {{3, "(3+i)%n", "(4+i)%n"}}}}), "");
}

// The stripes of generate_lighthouse(): the count of the rings and the slots of the bands follow a number.
TEST(Geometry_graph_parts, a_formula_profile_repeats_its_rows_and_names_the_slots_of_bands)
{
    for (const int bands : {1, 3, 6}) {
        const int            stripes = (2 * bands) + 1;
        Part_graph           test;
        Geometry_graph_node& count   = test.add("integer", {{"value", stripes + 1}});
        Geometry_graph_node& tower   = test.add("formula_profile", {{"rows", {"a + (b - a) * i / (n - 1); c * i / (n - 1); 1 - i % 2"}}, {"inputs", {{{"name", "a"}, {"value", 2.0f}}, {{"name", "b"}, {"value", 1.5f}}, {{"name", "c"}, {"value", 6.0f}}}}});
        Geometry_graph_node& lathe   = test.add("lathe", {{"segments", 9}, {"slot", 2}});
        Geometry_graph_node& meshes  = test.add("part_to_geometry");
        test.connect(count, tower,  1);
        test.connect(tower, lathe,  1);
        test.connect(lathe, meshes, 0);
        test.graph.evaluate();
        EXPECT_EQ(tower.get_evaluation_problem(), "");
        std::vector<editor::Kit_lathe_ring> rings;
        std::vector<uint32_t>               slots;
        for (int k = 0; k <= stripes; ++k) {
            rings.push_back({.radius = static_cast<float>(2.0 + (-0.5 * k / stripes)), .y = static_cast<float>(6.0 * k / stripes)});
            if (k < stripes) {
                slots.push_back(((k % 2) == 1) ? 1u : 0u);
            }
        }
        EXPECT_EQ(get_bits(meshes), build([&](Kit_mesh_builder& builder) {
            static_cast<void>(editor::add_lathe(builder, Kit_frame{}, editor::Kit_lathe{.rings = rings, .segments = 9, .band_slots = slots}));
        }));
    }
}

// A loop's last band ends at its first ring, and a row without a slot has the part's.
TEST(Geometry_graph_parts, a_loop_and_joined_profiles_keep_their_slots)
{
    Part_graph           test;
    Geometry_graph_node& plain  = test.add("profile", {{"rows", {{1.0f, 0.0f}, {1.0f, 1.0f}}}});
    Geometry_graph_node& inner  = test.add("formula_profile", {{"rows", {"0.5; 1; 3", "0.5; 0; -1"}}});
    Geometry_graph_node& lathe  = test.add("lathe", {{"segments", 6}, {"slot", 1}, {"bottom", "loop"}});
    Geometry_graph_node& meshes = test.add("part_to_geometry");
    test.connect(plain, inner,  0);
    test.connect(inner, lathe,  1);
    test.connect(lathe, meshes, 0);
    test.graph.evaluate();
    EXPECT_EQ(lathe.get_output(0).get_part()->get_slot_count(), 4u);
    EXPECT_EQ(get_bits(meshes), build([&](Kit_mesh_builder& builder) {
        const std::array<editor::Kit_lathe_ring, 4> rings{{{1.0f, 0.0f}, {1.0f, 1.0f}, {0.5f, 1.0f}, {0.5f, 0.0f}}};
        const std::array<uint32_t, 4>               slots{1, 3, 1, 1};
        static_cast<void>(editor::add_lathe(builder, Kit_frame{}, editor::Kit_lathe{.rings = rings, .segments = 6, .bottom = editor::Kit_lathe_cap::loop, .top = editor::Kit_lathe_cap::loop, .band_slots = slots}));
    }));
}

TEST(Geometry_graph_parts, a_formula_profile_without_points_says_why)
{
    class Case
    {
    public:
        nlohmann::json parameters;
        const char*    problem;
    };
    for (const Case& entry : {
        Case{{{"rows", {"i / i; 0"}}},                    "the row 1 gives"},
        Case{{{"rows", {"1; i"}}, {"count", 256}},        ""},
        Case{{{"rows", {"1; i", "2; i"}}, {"count", 200}}, "400 points; a profile takes at most 256"},
        Case{{{"rows", {"1; 0; 16"}}},                    "the row 1 gives the slot 16"},
        Case{{{"rows", {"1; 0; -2"}}},                    "the row 1 gives the slot -2"}
    }) {
        Part_graph           test;
        Geometry_graph_node& node = test.add("formula_profile", entry.parameters);
        test.graph.evaluate();
        EXPECT_TRUE(node.get_evaluation_problem().starts_with(entry.problem)) << node.get_evaluation_problem();
        EXPECT_EQ(node.get_evaluation_problem().empty(), std::string_view{entry.problem}.empty());
        EXPECT_EQ(node.get_output(0).has_value(), node.get_evaluation_problem().empty());
        EXPECT_EQ(node.get_warnings().empty(), node.get_evaluation_problem().empty());
    }
    Part_graph           test;
    Geometry_graph_node& node = test.add("formula_profile");
    for (const nlohmann::json& bad : {nlohmann::json{{"rows", {"1"}}}, nlohmann::json{{"rows", {"1; 2; 3; 4"}}}, nlohmann::json{{"rows", {"1; k"}}}, nlohmann::json{{"rows", {"1; "}}}, nlohmann::json{{"count", 257}}}) {
        EXPECT_FALSE(node.refuse_parameters(bad).empty()) << bad;
    }
}

// Named rows run in their order; read above its row, or by itself, a name has the value of the index before.
TEST(Geometry_graph_parts, rows_of_values_carry_from_one_index_to_the_next)
{
    // The length along a curve, summed over its stations, beside the plain formula of each.
    Part_graph           test;
    Geometry_graph_node& sums = test.add("formula_profile", {{"count", 6}, {"rows", {
        "x = i * i", "more = select(eq(i, 0), 0, x - last)", "length = length + more", "last = x", "length; last"
    }}});
    // The bands of a barrel: staves a quarter apart, but not beside a hoop.
    Geometry_graph_node& staves = test.add("formula_profile", {{"count", 9}, {"rows", {
        "t = i / 4 - 1", "bool is_free = gt(abs(t - 0.45), 0.1)", "if is_free: 1; t; 0", "if eq(i, 5): 2; 0.4; 1", "if (eq(i, 5)): 2; 0.5"
    }}});
    test.graph.evaluate();
    ASSERT_TRUE(sums.get_output(0).get_profile()) << sums.get_evaluation_problem();
    EXPECT_EQ(sums.get_output(0).get_profile()->points, (std::vector<glm::vec2>{{0, 0}, {1, 1}, {4, 4}, {9, 9}, {16, 16}, {25, 25}}));
    ASSERT_TRUE(staves.get_output(0).get_profile()) << staves.get_evaluation_problem();
    EXPECT_EQ(staves.get_output(0).get_profile()->points, (std::vector<glm::vec2>{{1, -1}, {1, -0.75f}, {1, -0.5f}, {1, -0.25f}, {1, 0}, {1, 0.25f}, {2, 0.4f}, {2, 0.5f}, {1, 0.75f}, {1, 1}}));
    EXPECT_EQ(staves.get_output(0).get_profile()->slots,  (std::vector<int>{0, 0, 0, 0, 0, 0, 1, -1, 0, 0}));
    nlohmann::json written = nlohmann::json::object();
    staves.write_parameters(written);
    EXPECT_EQ(written["rows"][2], "if is_free: 1; t; 0");
}

TEST(Geometry_graph_parts, a_row_of_formula_points_is_a_ring_at_each_index)
{
    Part_graph           test;
    Geometry_graph_node& first   = test.add("formula_points", {{"rows", {"9; 8; 7"}}});
    Geometry_graph_node& number  = test.add("integer", {{"value", 3}});
    Geometry_graph_node& profile = test.add("profile", {{"rows", {{1.0f, 0.0f}, {2.0f, 5.0f}}}});
    Geometry_graph_node& rings   = test.add("formula_points", {{"inputs", {{{"name", "wide"}, {"value", 10.0f}}}}, {"rows", {
        "x = wide * p.x", "twice = 2 * j", "vec3 turned = j; j + x; twice", "x; p.y; 100 * i + j", "if eq(j, 1): m; n; turned.y + turned.z"
    }}});
    EXPECT_NE(rings.refuse_parameters({{"rows", {"vec3 turned = j; twice; 0", "twice = 2 * j", "0; 0; turned.y"}}}).find("'turned' depends on j and reads 'twice', which is not above it"), std::string::npos);
    test.connect(first,   rings, 0);
    test.connect(number,  rings, 2);
    test.connect(profile, rings, 3);
    test.graph.evaluate();
    ASSERT_TRUE(rings.get_output(0).get_points()) << rings.get_evaluation_problem() << rings.get_refused_parameters();
    EXPECT_EQ(rings.get_output(0).get_points()->positions, (std::vector<glm::vec3>{
        {9, 8, 7}, {10, 0, 0}, {10, 0, 1}, {10, 0, 2}, {3, 2, 13}, {20, 5, 100}, {20, 5, 101}, {20, 5, 102}, {3, 2, 23}
    }));
    EXPECT_EQ(first.get_output(0).get_points()->positions.size(), 1u); // the list before is as it was
}

TEST(Geometry_graph_parts, formula_points_without_points_say_why)
{
    class Case
    {
    public:
        nlohmann::json parameters;
        const char*    problem;
    };
    for (const Case& entry : {
        Case{{{"rows", {"0; i; 1 / j"}}, {"around", 2}},                       "the row 1 gives (0, 0, inf) at i = 0, j = 0"},
        Case{{{"rows", {"0; i; 0"}}, {"count", 4096}},                         ""},
        Case{{{"rows", {"0; i; j"}}, {"count", 100}, {"around", 50}},          "5000 points; a list of points takes at most 4096"},
        Case{{{"rows", {"p.x; 0; 0"}}},                                        "a row reads p, the point of a profile"},
        Case{{{"rows", {"x = 1 / (i - 1)", "x; 0; 0"}}, {"count", 2}},         "the row 'x' is inf at i = 1"},
        Case{{{"rows", {"int k = 1e12", "k; 0; 0"}}},                          "the row 'k' is"},
        Case{{{"rows", {"if 1 / i: 0; 0; 0"}}},                                "the condition of the row 1 is inf at i = 0"},
        Case{{{"rows", {"i; 0; 0"}}, {"count", 0}},                            ""}
    }) {
        Part_graph           test;
        Geometry_graph_node& node = test.add("formula_points", entry.parameters);
        test.graph.evaluate();
        EXPECT_TRUE(node.get_evaluation_problem().starts_with(entry.problem)) << node.get_evaluation_problem();
        EXPECT_EQ(node.get_evaluation_problem().empty(), std::string_view{entry.problem}.empty()) << node.get_evaluation_problem();
        EXPECT_EQ(node.get_output(0).has_value(), node.get_evaluation_problem().empty());
        EXPECT_EQ(node.get_warnings().empty(), node.get_evaluation_problem().empty());
    }
    Part_graph           test;
    Geometry_graph_node& node = test.add("formula_points");
    for (const auto& [parameters, message] : std::initializer_list<std::pair<nlohmann::json, const char*>>{
        {{{"rows", {"1; 2"}}},                      "'1; 2' is not 'x; y; z'"},
        {{{"rows", {"1; 2; 3; 4"}}},                "is not 'x; y; z'"},
        {{{"rows", {"if 1; 2; 3"}}},                "has no ':' after its condition"},
        {{{"rows", {"if : 1; 2; 3"}}},              "has no condition after 'if'"},
        {{{"rows", {"m = 1"}}},                     "two of the name 'm'"},
        {{{"rows", {"x = 1", "x = 2"}}},            "two of the name 'x'"},
        {{{"rows", {"x = y"}}},                     "the row 'x': "},
        {{{"rows", {"x = x + j"}}},                 "'x' depends on j and reads 'x'"},
        {{{"rows", {"p; 0; 0"}}},                   "'p' is a vec3"},
        {{{"inputs", {{{"name", "around"}}}}},      "'around' is an input the node has"},
        {{{"count", 4097}},                         "'count' must be from 0 to 4096"}
    }) {
        EXPECT_NE(node.refuse_parameters(parameters).find(message), std::string::npos) << parameters.dump() << ": " << node.refuse_parameters(parameters);
    }
}

namespace {

// Rings of points in one of the nodes that take them, beside the block called with the same points.
class Loft_case
{
public:
    [[nodiscard]] auto add_rings(const nlohmann::json& rows, const int count, const int around) -> Geometry_graph_node&
    {
        return test.add("formula_points", {{"rows", rows}, {"count", count}, {"around", around}});
    }

    [[nodiscard]] auto run(Geometry_graph_node& part) -> Bits
    {
        Geometry_graph_node& meshes = test.add("part_to_geometry");
        test.connect(part, meshes, 0);
        test.graph.evaluate();
        EXPECT_EQ(part.get_warnings(), std::vector<std::string>{});
        return get_bits(meshes);
    }

    Part_graph test;
};

[[nodiscard]] auto positions_of(const Geometry_graph_node& node) -> std::vector<glm::vec3>
{
    std::vector<glm::vec3> points = node.get_output(0).get_points() ? node.get_output(0).get_points()->positions : std::vector<glm::vec3>{};
    for (glm::vec3& point : points) {
        point = Kit_frame{}.at(point); // no -0
    }
    return points;
}

} // anonymous namespace

// add_tube() of industrial.pipe: the rings of a bore, a flange and a pipe, the lengths and slots of a profile.
TEST(Geometry_graph_parts, a_loft_takes_the_lengths_and_slots_of_a_profile)
{
    const nlohmann::json rows{{0.2f, 0.3f}, {0.2f, 0.0f}, {0.35f, 0.0f}, {0.35f, 0.1f}, {0.25f, 0.1f}, {0.25f, 2.0f}};
    Loft_case            loft;
    Geometry_graph_node& profile = loft.test.add("profile", {{"rows", rows}});
    Geometry_graph_node& slots   = loft.test.add("formula_profile", {{"count", 0}, {"rows", {"0; 0; 1"}}});
    Geometry_graph_node& rings   = loft.test.add("formula_points", {{"around", 9}, {"rows", {"a = pi * (2 * j + 1) / m", "p.y; -p.x * cos(a); -p.x * sin(a)"}}});
    Geometry_graph_node& part    = loft.test.add("loft", {{"ring_points", 9}, {"along", "profile"}, {"around_length", 2.5f}, {"seam_point", 0}, {"slot", 2}});
    loft.test.connect(profile, slots, 0);
    loft.test.connect(profile, rings, 3);
    loft.test.connect(rings,   part,  1);
    loft.test.connect(slots,   part,  3);
    const Bits bits = loft.run(part);
    std::vector<float> along{0.0f};
    for (std::size_t i = 1; i < rows.size(); ++i) {
        along.push_back(along.back() + glm::distance(glm::vec2{rows[i][0].get<float>(), rows[i][1].get<float>()}, glm::vec2{rows[i - 1][0].get<float>(), rows[i - 1][1].get<float>()}));
    }
    const std::vector<glm::vec3> points = positions_of(rings);
    EXPECT_EQ(bits, build([&](Kit_mesh_builder& builder) {
        builder.set_slot(2);
        static_cast<void>(editor::add_loft(builder, editor::Kit_loft{.points = points, .point_count = 9, .around_length = 2.5f, .ring_t = along, .seam_point = 0}));
    }));

    // Two points of the profile to a band, and a slot to each band.
    Loft_case            bands;
    Geometry_graph_node& fine   = bands.test.add("formula_profile", {{"count", 7}, {"rows", {"0; i * i; i / 2"}}});
    Geometry_graph_node& beam   = bands.add_rings({"i; 0; -0.5", "i; 1; -0.5", "i; 1; 0.5", "i; 0; 0.5"}, 4, 1);
    Geometry_graph_node& banded = bands.test.add("loft", {{"map", "along"}, {"along", "profile"}, {"seam_point", 2}, {"last_slot", 7}});
    bands.test.connect(beam, banded, 1);
    bands.test.connect(fine, banded, 3);
    const Bits                    banded_bits = bands.run(banded);
    const std::vector<glm::vec3>  beam_points = positions_of(beam);
    const std::array<float, 4>    beam_along{0.0f, 4.0f, 16.0f, 36.0f};
    const std::array<uint32_t, 3> band_slots{1, 2, 3};
    const std::array<uint32_t, 2> end_slots{1, 7};
    EXPECT_EQ(banded.get_output(0).get_part()->get_slot_count(), 8u);
    EXPECT_EQ(banded_bits, build([&](Kit_mesh_builder& builder) {
        static_cast<void>(editor::add_loft(builder, editor::Kit_loft{
            .points = beam_points, .point_count = 4, .band_slots = band_slots, .end_slots = end_slots, .map = editor::Kit_loft_map::along, .ring_t = beam_along, .seam_point = 2
        }));
    }));
}

// add_strip_prism(), add_railing_post() and the platform: the block's own measures, the seam by its rule, an end in a point.
TEST(Geometry_graph_parts, a_loft_measures_its_rings_and_finds_its_seam)
{
    Loft_case            loft;
    Geometry_graph_node& frame = loft.test.add("frame", {{"form", 5}, {"origin", {0.5f, 1.0f, 0.25f}}, {"direction", {1.0f, 0.0f, 0.0f}}});
    Geometry_graph_node& apex  = loft.test.add("formulas", {{"inputs", nlohmann::json::array()}, {"rows", {"vec3 at = 0.25; 3; 0"}}});
    Geometry_graph_node& rings = loft.add_rings({"1; 2 * i; -1", "-1; 2 * i; -1", "-1; 2 * i; 1", "1; 2 * i; 1"}, 2, 1);
    Geometry_graph_node& part  = loft.test.add("loft", {{"last_end", "point"}, {"map", "along"}, {"first_slot", 1}});
    loft.test.connect(frame, part, 0);
    loft.test.connect(rings, part, 1);
    loft.test.connect(apex,  part, 5);
    const Bits             bits  = loft.run(part);
    const Kit_frame        place = editor::make_kit_frame_along(glm::vec3{0.5f, 1.0f, 0.25f}, editor::kit_x_axis);
    std::vector<glm::vec3> points;
    for (const glm::vec3& point : positions_of(rings)) {
        points.push_back(place.at(point));
    }
    const std::array<uint32_t, 2> end_slots{1, 0};
    EXPECT_EQ(bits, build([&](Kit_mesh_builder& builder) {
        static_cast<void>(editor::add_loft(builder, editor::Kit_loft{
            .points = points, .point_count = 4, .last_end = editor::Kit_loft_end::fan, .last_point = place.at(glm::vec3{0.25f, 3.0f, 0.0f}), .end_slots = end_slots,
            .map = editor::Kit_loft_map::along, .seam_point = editor::get_kit_loft_texture_seam_point(points, 4), .flat_frame = editor::get_kit_flat_frame(place)
        }));
    }));
}

// The cap of the stone lantern: points at both ends, cells and hard lines that follow the sides, a hard ring.
TEST(Geometry_graph_parts, the_cells_and_hard_edges_of_a_loft_are_formulas)
{
    Loft_case            loft;
    Geometry_graph_node& rings = loft.add_rings({"r = select(eq(i, 0), 0.6, 1.2 - 0.25 * i)", "a = 2 * pi * j / m", "r * cos(a); 0.2 * i * i; -r * sin(a)"}, 4, 24);
    Geometry_graph_node& part  = loft.test.add("loft", {
        {"ring_points", 24}, {"first_end", "point"}, {"last_end", "point"}, {"last_point", {0.0f, 2.0f, 0.0f}}, {"along", "longest_cell"}, {"along_length", 2.5f},
        {"cells", "select(lt(2 * (j % 6), 6), 2, 1)"}, {"hard_rings", "eq(i, n - 1)"}, {"hard_lines", "eq(j % 6, 0)"}
    });
    loft.test.connect(rings, part, 1);
    const Bits                   bits   = loft.run(part);
    const std::vector<glm::vec3> points = positions_of(rings);
    std::vector<float>           along;
    editor::get_kit_longest_cell_t(points, 24, along);
    const float scale = 2.5f / along.back(); // the bands share the length stated
    for (float& t : along) {
        t *= scale;
    }
    const std::array<uint32_t, 1> hard_rings{3};
    EXPECT_EQ(bits, build([&](Kit_mesh_builder& builder) {
        const uint32_t first = editor::add_loft(builder, editor::Kit_loft{
            .points = points, .point_count = 24, .first_end = editor::Kit_loft_end::fan, .last_end = editor::Kit_loft_end::fan, .last_point = glm::vec3{0.0f, 2.0f, 0.0f},
            .cell = editor::Kit_loft_cell::mirrored, .mirror_run = 6, .hard_rings = hard_rings, .ring_t = along, .seam_point = editor::get_kit_loft_texture_seam_point(points, 24)
        });
        for (uint32_t line = 0; line < 24; line += 6) {
            for (uint32_t ring = 0; ring < 3; ++ring) {
                builder.add_hard_edge(first + (ring * 24) + line, first + ((ring + 1) * 24) + line);
            }
        }
    }));
}

// add_tower_string_course(), a loop, and add_tower_base(), whose concave ends have pieces.
TEST(Geometry_graph_parts, a_loft_may_be_a_loop_or_have_ends_of_pieces)
{
    Loft_case            loop;
    Geometry_graph_node& stations = loop.add_rings({"a = 2 * pi * i / n", "cos(a); 0; sin(a)", "1.2 * cos(a); 0.1; 1.2 * sin(a)", "cos(a); 0.3; sin(a)"}, 7, 1);
    Geometry_graph_node& course   = loop.test.add("loft", {{"ring_points", 3}, {"last_end", "loop"}, {"map", "along"}, {"around", "widest_cell"}, {"along", "longest_cell"}});
    loop.test.connect(stations, course, 1);
    const Bits                   course_bits = loop.run(course);
    const std::vector<glm::vec3> points      = positions_of(stations);
    std::vector<glm::vec3>       closed      = points;
    closed.insert(closed.end(), points.begin(), points.begin() + 3);
    std::vector<float> along;
    editor::get_kit_longest_cell_t(closed, 3, along);
    const float scale = editor::get_kit_around_length(along.back()) / along.back();
    for (float& t : along) {
        t *= scale;
    }
    std::vector<float> share;
    const float        around = editor::get_kit_widest_cell_s(points, 3, editor::Kit_loft_wrap::closed, share);
    EXPECT_EQ(course_bits, build([&](Kit_mesh_builder& builder) {
        static_cast<void>(editor::add_loft(builder, editor::Kit_loft{
            .points = points, .point_count = 3, .first_end = editor::Kit_loft_end::loop, .last_end = editor::Kit_loft_end::loop, .map = editor::Kit_loft_map::along,
            .around_length = around, .point_s = share, .ring_t = along, .seam_point = editor::get_kit_loft_texture_seam_point(points, 3)
        }));
    }));

    Loft_case            base;
    Geometry_graph_node& corners = base.add_rings({"0; 0; i", "2; 0; i", "2; 1; i", "1; 1; i", "1; 2; i", "0; 2; i"}, 3, 1);
    Geometry_graph_node& number  = base.test.add("integer", {{"value", 2}});
    Geometry_graph_node& ell     = base.test.add("loft", {{"ring_points", 6}, {"map", "along"}, {"cells", "select(eq(i, 0), 2, 0)"}, {"pieces", {{0, "1+2*i", "2+2*i", "3+2*i"}}}});
    base.test.connect(corners, ell, 1);
    base.test.connect(number,  ell, 8);
    const Bits                   ell_bits   = base.run(ell);
    const std::vector<glm::vec3> ell_points = positions_of(corners);
    std::vector<editor::Kit_loft_cell> cells(12, editor::Kit_loft_cell::quad);
    std::fill_n(cells.begin(), 6, editor::Kit_loft_cell::diagonal_b);
    const std::vector<std::vector<uint32_t>> pieces{{0, 1, 2, 3}, {0, 3, 4, 5}};
    EXPECT_EQ(ell_bits, build([&](Kit_mesh_builder& builder) {
        static_cast<void>(editor::add_loft(builder, editor::Kit_loft{
            .points = ell_points, .point_count = 6, .cap_pieces = pieces, .cells = cells, .map = editor::Kit_loft_map::along, .seam_point = editor::get_kit_loft_texture_seam_point(ell_points, 6)
        }));
    }));
}

// The wire of machine.spring and the rope of the rope bridge.
TEST(Geometry_graph_parts, a_sweep_is_a_wire_or_a_rope)
{
    constexpr float      half = 0.05f;
    Loft_case            spring;
    Geometry_graph_node& sides   = spring.add_rings({"a = pi * i / 6", "cos(a); 0; -sin(a)"}, 25, 1);
    Geometry_graph_node& centers = spring.add_rings({"a = pi * i / 6", "0.5 * cos(a); 0.02 * i; -0.5 * sin(a)"}, 25, 1);
    Geometry_graph_node& scale   = spring.test.add("float", {{"value", -half}});
    Geometry_graph_node& wire    = spring.test.add("sweep", {{"up_scale", half}, {"cell", "diagonal_a"}, {"along", "longest_cell"}, {"slot", 3}});
    spring.test.connect(centers, wire, 1);
    spring.test.connect(sides,   wire, 2);
    spring.test.connect(scale,   wire, 5);
    const Bits                             wire_bits = spring.run(wire);
    std::vector<editor::Kit_sweep_station> stations;
    for (std::size_t i = 0; i < 25; ++i) {
        stations.push_back({.center = positions_of(centers)[i], .side = positions_of(sides)[i], .up = editor::kit_y_axis});
    }
    EXPECT_EQ(wire_bits, build([&](Kit_mesh_builder& builder) {
        std::vector<float> along;
        editor::get_kit_wire_station_s(stations, half, half, along);
        builder.set_slot(3);
        static_cast<void>(editor::add_kit_wire(builder, stations, half, half, along));
    }));

    Loft_case            bridge;
    Geometry_graph_node& hanging = bridge.add_rings({"x = i - 3", "x; 0.1 * x * x; 0"}, 7, 1);
    Geometry_graph_node& rope    = bridge.test.add("sweep", {{"side_scale", -half}, {"up_scale", half}, {"shading", "smooth"}});
    bridge.test.connect(hanging, rope, 1);
    const Bits rope_bits = bridge.run(rope);
    stations.clear();
    for (const glm::vec3& center : positions_of(hanging)) {
        stations.push_back({.center = center, .side = -half * editor::kit_z_axis, .up = half * editor::kit_y_axis});
    }
    EXPECT_EQ(rope_bits, build([&](Kit_mesh_builder& builder) {
        const std::array<glm::vec2, 4> section{{{0.0f, -1.0f}, {1.0f, 0.0f}, {0.0f, 1.0f}, {-1.0f, 0.0f}}};
        static_cast<void>(editor::add_sweep(builder, editor::Kit_sweep{.stations = stations, .section = section, .shading = editor::Kit_loft_shading::smooth}));
    }));
}

// add_arch_arm(): a section of its own, an up of each station, the lengths of a finer curve; in a turned frame.
TEST(Geometry_graph_parts, a_sweep_carries_a_section_along_a_curve_of_stated_length)
{
    Loft_case            arch;
    Geometry_graph_node& frame   = arch.test.add("frame", {{"form", 1}, {"origin", {1.0f, 0.0f, 2.0f}}, {"direction", {0.6f, 0.0f, 0.8f}}});
    Geometry_graph_node& centers = arch.add_rings({"a = pi * i / 10", "cos(a); 1.5 * sin(a); 0"}, 6, 1);
    Geometry_graph_node& ups     = arch.add_rings({"a = pi * i / 10", "cos(a); sin(a); 0"}, 6, 1);
    Geometry_graph_node& section = arch.test.add("profile", {{"rows", {{1.0f, 0.0f}, {1.0f, 1.0f}, {-1.0f, 1.0f}, {-1.0f, 0.0f}}}});
    Geometry_graph_node& outer   = arch.test.add("formula_profile", {{"count", 21}, {"rows", {"a = pi * i / 40", "1.3 * cos(a); 1.8 * sin(a)"}}});
    Geometry_graph_node& arm     = arch.test.add("sweep", {{"side_scale", 0.4f}, {"up_scale", 0.3f}, {"along", "profile"}});
    arch.test.connect(frame,   arm, 0);
    arch.test.connect(centers, arm, 1);
    arch.test.connect(ups,     arm, 3);
    arch.test.connect(section, arm, 4);
    arch.test.connect(outer,   arm, 7);
    const Bits      bits  = arch.run(arm);
    const Kit_frame place = editor::make_kit_frame_turned(glm::vec3{1.0f, 0.0f, 2.0f}, glm::vec3{0.6f, 0.0f, 0.8f});
    const Kit_frame turn{.x = place.x, .y = place.y, .z = place.z};
    std::vector<editor::Kit_sweep_station> stations;
    std::vector<float>                     along(6, 0.0f);
    for (std::size_t i = 0; i < 6; ++i) {
        stations.push_back({.center = place.at(positions_of(centers)[i]), .side = turn.at(glm::vec3{0.0f, 0.0f, 0.4f}), .up = turn.at(0.3f * positions_of(ups)[i])});
    }
    float length = 0.0f;
    for (std::size_t i = 1; i < 21; ++i) {
        length += glm::distance(outer.get_output(0).get_profile()->points[i], outer.get_output(0).get_profile()->points[i - 1]);
        if ((i % 4) == 0) {
            along[i / 4] = length;
        }
    }
    EXPECT_EQ(bits, build([&](Kit_mesh_builder& builder) {
        static_cast<void>(editor::add_sweep(builder, editor::Kit_sweep{.stations = stations, .section = section.get_output(0).get_profile()->points, .station_s = along}));
    }));
}

// add_bored_prism() of machine.nut standing, and a lobe of machine.camshaft along X, whose outline starts turned.
TEST(Geometry_graph_parts, a_bored_plate_has_a_point_of_the_bore_to_each_of_the_outline)
{
    for (const bool is_lying : {false, true}) {
        const glm::vec3      origin{0.25f, 0.5f, -0.75f};
        const int            count   = is_lying ? 16 : 12;
        const nlohmann::json rows    = is_lying
            ? nlohmann::json{"a = 0.4 + 2 * pi * i / n", "r = 0.5 + 0.1 * cos(2 * pi * i / n)", "r * cos(a); -r * sin(a)"}
            : nlohmann::json{"r = select(i % 2, 0.5 * sqrt(3), 1)", "a = 2 * pi * i / n", "r * cos(a); -r * sin(a)"};
        Loft_case            plate;
        Geometry_graph_node& frame   = plate.test.add("frame", {{"form", is_lying ? 5 : 0}, {"origin", {origin.x, origin.y, origin.z}}, {"direction", {1.0f, 0.0f, 0.0f}}});
        Geometry_graph_node& outline = plate.test.add("formula_profile", {{"count", count}, {"rows", rows}});
        Geometry_graph_node& bore    = plate.test.add("float", {{"value", 0.3f}});
        Geometry_graph_node& part    = plate.test.add("bored_plate", {{"low_y", -0.1f}, {"high_y", 0.4f}, {"slot", 1}});
        plate.test.connect(frame,   part, 0);
        plate.test.connect(outline, part, 1);
        plate.test.connect(bore,    part, 2);
        const Bits             bits  = plate.run(part);
        const Kit_frame        place = is_lying ? editor::make_kit_frame_along(origin, editor::kit_x_axis) : Kit_frame{.origin = origin};
        std::vector<glm::vec2> rim   = outline.get_output(0).get_profile()->points;
        std::vector<glm::vec3> points;
        for (const std::pair<bool, float>& ring : {std::pair<bool, float>{false, -0.1f}, {false, 0.4f}, {true, 0.4f}, {true, -0.1f}}) {
            for (const glm::vec2& point : rim) {
                const glm::vec2 at = ring.first ? (0.3f * glm::normalize(point)) : point;
                points.push_back(place.at(glm::vec3{at.x, ring.second, at.y}));
            }
        }
        EXPECT_EQ(bits, build([&](Kit_mesh_builder& builder) {
            builder.set_slot(1);
            editor::add_kit_bored_plate(builder, points, count, editor::get_kit_texture_seam_point(place, rim), editor::get_kit_flat_frame(place));
        })) << is_lying;
    }
}

// A room around an axis out of its middle, with a doorway and two arrow slits over each other; and a round one, whose doorway is wider
// than a side, so that its faces have corners of their own.
TEST(Geometry_graph_parts, a_ring_wall_has_openings_through_it)
{
    class Case
    {
    public:
        nlohmann::json outer;
        nlohmann::json inner;
        nlohmann::json doorway;
        nlohmann::json slits;
        GEO::index_t   facet_count;
    };
    const nlohmann::json circle{"a = 2 * pi * (i - 5) / 12", "r = 2", "r * sin(a); r * cos(a)"};
    const nlohmann::json inside{"a = 2 * pi * (i - 5) / 12", "r = 1.6", "r * sin(a); r * cos(a)"};
    for (const Case& entry : {
        // 8 lines through the wall in 6 bands: 86 faces, 14 in the openings' sides and 24 level ones.
        Case{
            .outer       = {"2; 2", "2; -1.5", "-1.5; -1.5", "-1.5; 2"},
            .inner       = {"1.7; 1.7", "1.7; -1.2", "-1.2; -1.2", "-1.2; 1.7"},
            .doorway     = {"-0.5; 0; 2", "-0.5; 0; 1.7", "0.5; 2; 2", "0.5; 2; 1.7"},
            .slits       = {"low = 1 + 1.25 * i", "2; low; 0.25", "1.85; low; 0.0625", "1.7; low; 0.25", "2; low + 0.75; -0.25", "1.85; low + 0.75; -0.0625", "1.7; low + 0.75; -0.25"},
            .facet_count = 124
        },
        // Two corners lie beside the doorway outside and in it inside, so 12 lines join 14 points: 50 faces, 2 sides and 40 level ones.
        Case{
            .outer       = circle,
            .inner       = inside,
            .doorway     = {"-0.9; 0; sqrt(4 - 0.81)", "-0.9; 0; sqrt(2.56 - 0.81)", "0.9; 2; sqrt(4 - 0.81)", "0.9; 2; sqrt(2.56 - 0.81)"},
            .slits       = {"if lt(i, 0): 0; 0; 0"},
            .facet_count = 92
        }
    }) {
        Loft_case            wall;
        Geometry_graph_node& frame   = wall.test.add("frame", {{"form", 1}, {"origin", {0.25f, 0.5f, -0.75f}}, {"direction", {0.6f, 0.0f, 0.8f}}});
        Geometry_graph_node& outer   = wall.test.add("formula_profile", {{"count", (entry.outer == circle) ? 12 : 1}, {"rows", entry.outer}});
        Geometry_graph_node& inner   = wall.test.add("formula_profile", {{"count", (entry.outer == circle) ? 12 : 1}, {"rows", entry.inner}});
        Geometry_graph_node& doorway = wall.test.add("formula_points", {{"rows", entry.doorway}});
        Geometry_graph_node& slits   = wall.test.add("formula_points", {{"rows", entry.slits}, {"count", 2}});
        Geometry_graph_node& high    = wall.test.add("float", {{"value", 4.0f}});
        Geometry_graph_node& part    = wall.test.add("ring_wall", {{"clearance", 0.1f}, {"slot", 1}});
        wall.test.connect(frame,   part, 0);
        wall.test.connect(outer,   part, 1);
        wall.test.connect(inner,   part, 2);
        wall.test.connect(high,    part, 4);
        wall.test.connect(doorway, part, 5);
        wall.test.connect(slits,   part, 6);
        const Bits bits = wall.run(part);

        std::vector<editor::Kit_wall_opening> openings;
        const std::vector<glm::vec3>          sides = doorway.get_output(0).get_points()->positions;
        const auto                            plan  = [](const glm::vec3& point) { return glm::vec2{point.x, point.z}; };
        openings.push_back({.jambs = {{{.outer = plan(sides[0]), .inner = plan(sides[1])}, {.outer = plan(sides[2]), .inner = plan(sides[3])}}}, .low_y = 0.0f, .high_y = 2.0f});
        const std::vector<glm::vec3> through = slits.get_output(0).get_points()->positions;
        for (std::size_t k = 0; k < through.size(); k += 6) {
            openings.push_back({
                .jambs = {{
                    {.outer = plan(through[k]),     .inner = plan(through[k + 2]), .throat = plan(through[k + 1])},
                    {.outer = plan(through[k + 3]), .inner = plan(through[k + 5]), .throat = plan(through[k + 4])}
                }},
                .low_y  = through[k].y,
                .high_y = through[k + 3].y
            });
        }
        const editor::Kit_ring_wall given{
            .outer = outer.get_output(0).get_profile()->points, .inner = inner.get_output(0).get_profile()->points, .high_y = 4.0f, .openings = openings, .clearance = 0.1f
        };
        const Kit_frame place = editor::make_kit_frame_turned(glm::vec3{0.25f, 0.5f, -0.75f}, glm::vec3{0.6f, 0.0f, 0.8f});
        EXPECT_EQ(bits, build([&](Kit_mesh_builder& builder) {
            builder.set_slot(1);
            editor::add_kit_ring_wall(builder, place, given);
        }));
        Kit_mesh_builder builder;
        editor::add_kit_ring_wall(builder, Kit_frame{}, given);
        GEO::Mesh mesh{3, true};
        builder.write(mesh);
        const editor::Kit_mesh_report report = editor::check_kit_mesh(mesh);
        EXPECT_TRUE(report.is_valid()) << editor::describe_kit_mesh_problem(report);
        EXPECT_EQ(mesh.facets.nb(), entry.facet_count);
    }
}

TEST(Geometry_graph_parts, points_that_make_no_ring_wall_are_refused)
{
    constexpr std::size_t c_inner_slot    = 2;
    constexpr std::size_t c_openings_slot = 5;
    constexpr std::size_t c_splayed_slot  = 6;
    const nlohmann::json  nought  = nlohmann::json::object();
    const nlohmann::json  inner{"1.7; 1.7", "1.7; -1.7", "-1.7; -1.7", "-1.7; 1.7"};
    const nlohmann::json  doorway{"-0.5; 0; 2", "-0.5; 0; 1.7", "0.5; 0.5; 2", "0.5; 0.5; 1.7"};
    for (const auto& [slot, rows, parameters, message] : std::initializer_list<std::tuple<std::size_t, nlohmann::json, nlohmann::json, const char*>>{
        {c_openings_slot, doorway,                                                          nought,                               ""},
        {c_inner_slot,    {"1.7; 1.7", "1.7; -1.7", "-1.7; -1.7"},                          nought,                               "The inner outline has 3 points and the outer one 4"},
        {c_inner_slot,    {"1.7; 1.7", "-1.7; 1.7", "-1.7; -1.7", "1.7; -1.7"},             nought,                               "The inner outline does not run counter-clockwise around the axis"},
        {c_inner_slot,    {"1.7; 1.7", "2; -1.7", "-1.7; -1.7", "-1.7; 1.7"},               nought,                               "The inner outline reaches the outer one at the point 2"},
        {c_openings_slot, doorway,                                                          {{"low_y", 1.0f}},                    "The wall has no height"},
        {c_openings_slot, doorway,                                                          {{"low_y", 0.25f}},                   "The opening 1 goes from the height 0 to 0.5, in a wall from 0.25 to 1"},
        {c_openings_slot, doorway,                                                          {{"high_y", 0.500005f}},              "The heights 0.5 and 0.500005 are nearly one"},
        {c_openings_slot, doorway,                                                          {{"clearance", -1.0f}},               "The clearance is -1"},
        {c_openings_slot, {"-0.5; 0; 2", "-0.5; 0; 1.7", "0.5; 0.5; 2"},                    nought,                               "The 3 points of the openings are no whole number of 4"},
        {c_openings_slot, {"-0.5; 0; 2", "-0.5; 0.25; 1.7", "0.5; 0.5; 2", "0.5; 0.5; 1.7"}, nought,                              "The points 0 to 1 of the openings, counted from 0, are not at one height"},
        {c_openings_slot, {"0.5; 0; 2", "0.5; 0; 1.7", "-0.5; 0.5; 2", "-0.5; 0.5; 1.7"},   nought,                               "The opening 1 does not run counter-clockwise from its first side to its second"},
        {c_openings_slot, {"-0.5; 0; 1.7", "-0.5; 0; 2", "0.5; 0.5; 1.7", "0.5; 0.5; 2"},   nought,                               "The opening 1 does not go from the outer face to the inner one"},
        {c_openings_slot, {"-0.5 + i / 2; 0; 2", "-0.5 + i / 2; 0; 1.7", "0.5 + i / 2; 0.5; 2", "0.5 + i / 2; 0.5; 1.7"}, {{"count", 2}}, "Two openings overlap on the outer face"},
        {c_openings_slot, {"-2; 0; 2", "-1.7; 0; 1.7", "0.5; 0.5; 2", "0.5; 0.5; 1.7"},     {{"clearance", 0.0f}},                ""}, // a side at a corner
        {c_openings_slot, {"1 / i; 0; 0"},                                                  nought,                               "The points of the openings have no output"},
        {c_splayed_slot,  doorway,                                                          nought,                               "The 4 points of the splayed openings are no whole number of 6"},
        {c_splayed_slot,  {"-0.5; 0; 2", "-0.5; 0; 2.5", "-0.5; 0; 1.7", "0.5; 0.5; 2", "0.5; 0.5; 1.8", "0.5; 0.5; 1.7"}, nought,  "The opening 1 has its middle point outside the wall"}
    }) {
        const bool           is_inner = slot == c_inner_slot;
        nlohmann::json       fields   = parameters;
        const int            count    = fields.value("count", 1);
        fields.erase("count");
        Part_graph           test;
        Geometry_graph_node& part = test.add("ring_wall", fields);
        test.connect(test.add("formula_profile", {{"rows", {"2; 2", "2; -2", "-2; -2", "-2; 2"}}}), part, 1);
        test.connect(test.add("formula_profile", {{"rows", is_inner ? rows : inner}}),              part, c_inner_slot);
        if (!is_inner) {
            test.connect(test.add("formula_points", {{"rows", rows}, {"count", count}}), part, slot);
        }
        test.graph.evaluate();
        const std::vector<std::string> warnings = part.get_warnings();
        EXPECT_EQ(warnings.empty(), std::string_view{message}.empty()) << message;
        EXPECT_TRUE(warnings.empty() || (warnings.front().find(message) != std::string::npos)) << warnings.front();
        EXPECT_EQ(part.get_output(0).get_part()->get_part_count(), warnings.empty() ? 1u : 0u);
    }
    Part_graph           test;
    Geometry_graph_node& part = test.add("ring_wall");
    test.graph.evaluate();
    EXPECT_EQ(part.get_warnings(), std::vector<std::string>{"The wall has no outer outline"});
    test.connect(test.add("formula_profile", {{"rows", {"2; 2", "2; -2", "-2; -2", "-2; 2"}}}), part, 1);
    test.graph.evaluate();
    EXPECT_EQ(part.get_warnings(), std::vector<std::string>{"The wall has no inner outline"});
    for (const nlohmann::json& bad : {nlohmann::json{{"slot", 16}}, nlohmann::json{{"clearance", "wide"}}, nlohmann::json{{"high y", 1.0f}}}) {
        EXPECT_FALSE(part.refuse_parameters(bad).empty()) << bad;
    }
}

namespace {

using Plan = std::vector<glm::vec2>;

// Seen from above, a square room of 4 m with walls 0.3 m thick, and what a case changes.
class Wall_case
{
public:
    [[nodiscard]] auto get_wall() const -> editor::Kit_ring_wall
    {
        return {.outer = outer, .inner = inner, .low_y = 0.0f, .high_y = high_y, .openings = openings, .clearance = clearance};
    }
    [[nodiscard]] auto check() const -> std::string { return editor::check_kit_ring_wall(get_wall()); }
    // The problem of the mesh, the concave faces that the report's text names last among them.
    [[nodiscard]] auto get_mesh_problem() const -> std::string
    {
        Kit_mesh_builder builder;
        editor::add_kit_ring_wall(builder, Kit_frame{}, get_wall());
        GEO::Mesh mesh{3, true};
        builder.write(mesh);
        const editor::Kit_mesh_report report = editor::check_kit_mesh(mesh);
        return report.is_valid() ? std::string{} : report.problems.front();
    }
    // Through the side at x = 2, whose first jamb is at z = 0.5; with the half width of a throat it is a slit.
    void open(const float low_y, const float top_y, const std::optional<float> throat = {})
    {
        editor::Kit_wall_opening opening{.jambs = {{{.outer = {2.0f, 0.5f}, .inner = {1.7f, 0.5f}}, {.outer = {2.0f, -0.5f}, .inner = {1.7f, -0.5f}}}}, .low_y = low_y, .high_y = top_y};
        if (throat.has_value()) {
            opening.jambs[0].throat = glm::vec2{1.85f, throat.value()};
            opening.jambs[1].throat = glm::vec2{1.85f, -throat.value()};
        }
        openings.push_back(opening);
    }

    Plan                                  outer{{2.0f, 2.0f}, {2.0f, -2.0f}, {-2.0f, -2.0f}, {-2.0f, 2.0f}};
    Plan                                  inner{{1.7f, 1.7f}, {1.7f, -1.7f}, {-1.7f, -1.7f}, {-1.7f, 1.7f}};
    std::vector<editor::Kit_wall_opening> openings;
    float                                 high_y   {4.0f};
    float                                 clearance{0.1f};
};

[[nodiscard]] auto get_plan_point(const float angle, const float distance) -> glm::vec2
{
    return distance * glm::vec2{std::sin(angle), std::cos(angle)};
}

} // anonymous namespace

TEST(Geometry_graph_parts, a_ring_wall_that_would_not_close_is_refused)
{
    constexpr float nan = std::numeric_limits<float>::quiet_NaN();
    class Case
    {
    public:
        const char*                     message;
        std::function<void(Wall_case&)> change;
    };
    for (const Case& entry : {
        Case{"",                                                       [](Wall_case& wall) { wall.open(1.0f, 2.0f, 0.1f); }},
        Case{"The outer outline is not finite",                        [](Wall_case& wall) { wall.outer[1].x = nan; }},
        Case{"The inner outline is not finite",                        [](Wall_case& wall) { wall.inner[3].y = nan; }},
        Case{"The outer outline has 2 points; it takes 3 or more",     [](Wall_case& wall) { wall.outer.resize(2); wall.inner.resize(2); }},
        Case{"The outer outline runs around the axis more than once",  [](Wall_case& wall) {
            wall.outer.clear();
            wall.inner.clear();
            for (int k = 0; k < 7; ++k) {
                wall.outer.push_back(get_plan_point(4.0f * std::numbers::pi_v<float> * static_cast<float>(k) / 7.0f, 2.0f));
                wall.inner.push_back(0.8f * wall.outer.back());
            }
        }},
        Case{"The opening 1 is not finite",                            [](Wall_case& wall) { wall.open(0.0f, 1.0f); wall.openings[0].jambs[1].outer.y = nan; }},
        Case{"The opening 1 is not finite",                            [](Wall_case& wall) { wall.open(1.0f, 2.0f, 0.1f); wall.openings[0].jambs[0].throat->x = nan; }},
        Case{"The outer face has 2 points; it takes 3 or more",        [](Wall_case& wall) { wall.open(0.0f, 1.0f); wall.clearance = 100.0f; }},
        // The clearance leaves one corner, opposite a narrow opening.
        Case{"The outer face goes around no room",                     [](Wall_case& wall) {
            wall.outer     = {{1.0f, 1.7f}, {1.0f, -1.7f}, {-2.0f, 0.0f}};
            wall.inner     = {{0.8f, 1.36f}, {0.8f, -1.36f}, {-1.6f, 0.0f}};
            wall.clearance = 3.0f;
            wall.openings  = {{.jambs = {{{.outer = {1.0f, 0.004f}, .inner = {0.8f, 0.004f}}, {.outer = {1.0f, -0.004f}, .inner = {0.8f, -0.004f}}}}, .low_y = 0.0f, .high_y = 1.0f}};
        }},
        Case{"The points of the inner face come in another order",     [](Wall_case& wall) {
            // Two passages that cross in the wall.
            wall.openings.push_back({.jambs = {{{.outer = {2.0f,  0.2f}, .inner = {1.7f, -0.1f}}, {.outer = {2.0f,  0.1f}, .inner = {1.7f, -0.2f}}}}, .low_y = 0.0f, .high_y = 1.0f});
            wall.openings.push_back({.jambs = {{{.outer = {2.0f, -0.1f}, .inner = {1.7f,  0.2f}}, {.outer = {2.0f, -0.2f}, .inner = {1.7f,  0.1f}}}}, .low_y = 0.0f, .high_y = 1.0f});
        }},
        Case{"Two openings overlap on the inner face",                 [](Wall_case& wall) {
            wall.open(0.0f, 1.0f);
            wall.openings.push_back({.jambs = {{{.outer = {2.0f, -0.6f}, .inner = {1.7f, -0.4f}}, {.outer = {2.0f, -1.0f}, .inner = {1.7f, -1.0f}}}}, .low_y = 0.0f, .high_y = 1.0f});
        }},
        Case{"Two points of the outer face are one",                   [](Wall_case& wall) {
            wall.open(0.0f, 1.0f);
            wall.openings.push_back({.jambs = {{{.outer = {2.0f, -0.5f}, .inner = {1.7f, -0.6f}}, {.outer = {2.0f, -1.0f}, .inner = {1.7f, -1.0f}}}}, .low_y = 0.0f, .high_y = 1.0f});
        }},
        // An end of the wall goes on to the middle points of a slit, but not back from them.
        Case{"",                                                       [](Wall_case& wall) { wall.open(0.0f, 1.0f, 0.1f); }},
        Case{"",                                                       [](Wall_case& wall) { wall.open(3.0f, 4.0f, 0.1f); }},
        Case{"",                                                       [](Wall_case& wall) { wall.open(0.0f, 4.0f, 0.1f); }},
        Case{"",                                                       [](Wall_case& wall) { wall.open(0.0f, 1.0f, 0.1f); wall.open(3.0f, 4.0f, 0.1f); }},
        Case{"",                                                       [](Wall_case& wall) { wall.open(1.0f, 2.0f, 0.5f); }}, // straight sides with a middle point
        Case{"The opening 1 reaches the low or high y of the wall",    [](Wall_case& wall) { wall.open(0.0f, 1.0f, 0.5f); }},
        Case{"The opening 1 reaches the low or high y of the wall",    [](Wall_case& wall) { wall.open(3.0f, 4.0f, 0.5f); }},
        // Middle points in the wrong place.
        Case{"The opening 1 has its middle points in another order",   [](Wall_case& wall) { wall.open(1.0f, 2.0f, -0.1f); }},
        Case{"The opening 1 has a middle point that is not between",   [](Wall_case& wall) { wall.open(1.0f, 2.0f, 0.8f); }},
        Case{"The opening 1 has a middle point that is not between",   [](Wall_case& wall) {
            wall.open(1.0f, 2.0f, 0.1f);
            wall.openings[0].jambs[0].throat = glm::vec2{-1.85f, -0.1f};
            wall.openings[0].jambs[1].throat = glm::vec2{-1.85f, 0.1f};
        }},
        Case{"The opening 1 bends inward at a middle point",           [](Wall_case& wall) { wall.open(1.0f, 2.0f, 0.1f); wall.openings[0].jambs[0].throat = glm::vec2{1.99f, -0.05f}; }},
        // An inner outline that is turned.
        Case{"The inner outline is turned against the outer one: the wall folds or bends inward between the points 1 and 2", [](Wall_case& wall) {
            wall.inner = {{1.0f, -1.0f}, {-1.0f, -1.0f}, {-1.0f, 1.0f}, {1.0f, 1.0f}};
        }},
        Case{"The inner outline is turned against the outer one",      [](Wall_case& wall) { wall.inner = {{-1.0f, -1.0f}, {-1.0f, 1.0f}, {1.0f, 1.0f}, {1.0f, -1.0f}}; }},
        // A side in the direction of a corner, which it takes the place of.
        Case{"",                                                       [](Wall_case& wall) {
            wall.open(0.0f, 1.0f);
            wall.openings[0].jambs[0] = {.outer = {2.0f, 2.0f}, .inner = {1.7f, 1.7f}};
            wall.clearance = 0.0f;
        }},
        Case{"",                                                       [](Wall_case& wall) {
            wall.open(0.0f, 1.0f);
            wall.openings[0].jambs[1] = {.outer = {1.99f, -1.99f}, .inner = {1.69f, -1.69f}};
            wall.clearance = 0.0f;
        }},
        // A side that is not on an outline.
        Case{"The opening 1 has a point that is not on the outer outline, at (5, 0.5)", [](Wall_case& wall) { wall.open(0.0f, 1.0f); wall.openings[0].jambs[0].outer.x = 5.0f; }},
        Case{"The opening 1 has a point that is not on the inner outline, at (1.5, -0.5)", [](Wall_case& wall) { wall.open(0.0f, 1.0f); wall.openings[0].jambs[1].inner.x = 1.5f; }}
    }) {
        Wall_case wall;
        entry.change(wall);
        const std::string problem = wall.check();
        EXPECT_EQ(problem.empty(), std::string_view{entry.message}.empty()) << entry.message << ": " << problem;
        EXPECT_NE(problem.find(entry.message), std::string::npos) << problem;
        if (problem.empty()) {
            EXPECT_EQ(wall.get_mesh_problem(), "") << entry.message;
        }
    }
}

// Every wall the check takes has a mesh without an open edge or a concave face.
TEST(Geometry_graph_parts, a_ring_wall_that_is_not_refused_closes)
{
    constexpr float        turn = 2.0f * std::numbers::pi_v<float>;
    constexpr unsigned int wall_count = 1500;
    std::size_t            made_counts[2]{}; // with straight openings alone, with splayed ones
    for (unsigned int seed = 0; seed < wall_count; ++seed) {
        std::mt19937 random{seed};
        const auto   draw       = [&random](const float low, const float high) { return low + ((high - low) * (static_cast<float>(random()) / 4294967296.0f)); };
        const auto   draw_count = [&random](const unsigned int count) { return random() % count; };
        const auto   get_reach  = [](const Plan& outline, const float angle) {
            const glm::vec2 at = get_plan_point(angle, 1.0f);
            for (std::size_t k = 0; k < outline.size(); ++k) {
                const glm::vec2& a    = outline[k];
                const glm::vec2  side = outline[(k + 1) % outline.size()] - a;
                const float      det  = (at.x * side.y) - (at.y * side.x);
                const float      t    = ((a.x * side.y) - (a.y * side.x)) / det;
                const float      u    = ((a.x * at.y) - (a.y * at.x)) / det;
                if ((t > 0.0f) && (u >= -1.0e-6f) && (u <= (1.0f + 1.0e-6f))) {
                    return t;
                }
            }
            return 0.0f;
        };
        Wall_case          wall;
        const unsigned int corner_count = 3 + draw_count(8);
        const bool         is_even      = draw_count(2) == 0;
        const float        thickness    = draw(0.5f, 0.9f);
        const float        start        = draw(0.0f, turn);
        wall.outer.clear();
        wall.inner.clear();
        for (unsigned int k = 0; k < corner_count; ++k) {
            const float step     = turn / static_cast<float>(corner_count);
            const float angle    = start + (step * (static_cast<float>(k) + (is_even ? 0.0f : draw(-0.3f, 0.3f))));
            const float distance = is_even ? 2.0f : draw(1.6f, 2.4f);
            wall.outer.push_back(get_plan_point(angle, distance));
            wall.inner.push_back(get_plan_point(angle + ((draw_count(4) == 0) ? (step * draw(-0.3f, 0.3f)) : 0.0f), distance * thickness * draw(0.95f, 1.0f)));
        }
        wall.high_y = draw(1.0f, 4.0f);
        bool has_throats = false;
        for (unsigned int o = draw_count(4); o > 0; --o) {
            const float              middle    = (draw_count(6) == 0) ? (start + 0.1f) : draw(0.0f, turn); // the first corner is a side then
            const float              half      = (draw_count(6) == 0) ? 0.1f : draw(0.03f, 0.7f);
            const bool               is_slit   = draw_count(2) == 0;
            editor::Kit_wall_opening opening;
            for (const std::size_t side : {std::size_t{0}, std::size_t{1}}) {
                const float sign        = (side == 0) ? -1.0f : 1.0f;
                const float outer_angle = middle + (sign * half);
                const float inner_angle = middle + (sign * half * ((draw_count(2) == 0) ? 1.0f : draw(0.7f, 1.3f)));
                const float off         = (draw_count(3) == 0) ? draw(0.98f, 1.02f) : 1.0f;
                opening.jambs[side].outer = get_plan_point(outer_angle, off * get_reach(wall.outer, outer_angle));
                opening.jambs[side].inner = get_plan_point(inner_angle, off * get_reach(wall.inner, inner_angle));
                if (is_slit) {
                    const float angle = middle + (sign * half * draw(-0.1f, 1.2f));
                    opening.jambs[side].throat = get_plan_point(angle, glm::mix(get_reach(wall.inner, angle), get_reach(wall.outer, angle), draw(0.2f, 0.8f)));
                }
            }
            const unsigned int ends = draw_count(4); // at the low y, at the high y, at both or between them
            opening.low_y  = ((ends == 0) || (ends == 2)) ? 0.0f        : draw(0.05f, 0.4f * wall.high_y);
            opening.high_y = ((ends == 1) || (ends == 2)) ? wall.high_y : (opening.low_y + draw(0.1f, 0.4f * wall.high_y));
            wall.openings.push_back(opening);
            if ((opening.high_y < (wall.high_y - 0.3f)) && (draw_count(3) == 0)) { // another over it
                opening.low_y  = opening.high_y + draw(-0.02f, 0.2f);
                opening.high_y = (draw_count(2) == 0) ? wall.high_y : (opening.low_y + 0.05f);
                wall.openings.push_back(opening);
            }
            has_throats = has_throats || is_slit;
        }
        wall.clearance = std::array{0.0f, 0.05f, 0.1f, 0.3f}[draw_count(4)];
        if (wall.check().empty()) {
            made_counts[has_throats ? 1 : 0] += wall.openings.empty() ? 0 : 1;
            ASSERT_EQ(wall.get_mesh_problem(), "") << seed;
        }
    }
    EXPECT_GT(made_counts[0], wall_count / 20);
    EXPECT_GT(made_counts[1], wall_count / 20);
}

TEST(Geometry_graph_parts, points_that_make_no_solid_are_refused)
{
    class Case
    {
    public:
        const char*    type;
        nlohmann::json points;
        nlohmann::json part;
        const char*    message;
    };
    const nlohmann::json box    = {"1; i; -1", "-1; i; -1", "-1; i; 1", "1; i; 1"};
    const nlohmann::json nought = nlohmann::json::object();
    for (const Case& entry : {
        Case{"loft",  box,                                        nought,                              ""},
        Case{"loft",  box,                                        {{"ring_points", 3}},                "The 8 points are no whole number of rings of 3"},
        Case{"loft",  box,                                        {{"ring_points", 8}},                "The points make 1 ring of 8"},
        Case{"loft",  {"1; i; 1", "-1; i; 1", "-1; i; -1", "1; i; -1"}, nought,                        "inside out"},
        Case{"loft",  {"1; i; -1", "1; i; -1", "-1; i; 1", "1; i; 1"},  nought,                        "The points 0 and 1 of the ring 0 are one"},
        Case{"loft",  {"1; 0; -1", "-1; i; -1", "-1; i; 1", "1; i; 1"}, nought,                        "The point 0 of the rings 0 and 1 is one"},
        Case{"loft",  {"1; i; -1", "0; i; 0", "-1; i; 1", "1; i; 1"},   {{"seam_point", 4}},           "The seam is at the point 4 of 4"},
        Case{"loft",  {"0.9; i; 0", "1; i; -1", "-1; i; 0", "1; i; 1"}, nought,                        "The first ring is concave"},
        Case{"loft",  {"0.9; i; 0", "1; i; -1", "-1; i; 0", "1; i; 1"}, {{"last_end", "open"}},        "The first ring is concave"},
        Case{"loft",  {"0.9; i; 0", "1; i; -1", "-1; i; 0", "1; i; 1"}, {{"first_end", "open"}},       "The last ring is concave"},
        Case{"loft",  {"0.9; i; 0", "1; i; -1", "-1; i; 0", "1; i; 1"}, {{"first_end", "open"}, {"last_end", "open"}}, ""},
        Case{"loft",  {"1; i; 1", "-1; i; 1", "-1; i; -1", "1; i; -1"}, {{"last_end", "open"}},        ""},
        Case{"loft",  box,                                        {{"pieces", {{0, 1, 2}}}},           "The pieces do not cover the first ring once"},
        Case{"loft",  box,                                        {{"pieces", {{0, 1, 4}}}},           "The piece 1 has the point 4 of 4"},
        Case{"loft",  box,                                        {{"around_length", -1.0f}},          "The length around is -1"},
        Case{"loft",  box,                                        {{"along_length", -1.0f}},           "The length along is -1"},
        Case{"loft",  box,                                        {{"along", "profile"}},              "none is linked"},
        Case{"loft",  box,                                        {{"cells", "3 * i + j"}},            "The cells are 3 at i = 0, j = 3"},
        Case{"loft",  box,                                        {{"last_end", "point"}, {"last_point", {0.0f, -9.0f, 0.0f}}}, "inside out"},
        Case{"sweep", {"i; 0; 0"},                                {{"side_scale", -0.1f}},             ""},
        Case{"sweep", {"i; 0; 0"},                                nought,                              "inside out"},
        Case{"sweep", {"if eq(i, 0): i; 0; 0"},                   nought,                              "The sweep has 1 stations"},
        Case{"sweep", {"0; 0; 0"},                                nought,                              "The point 0 of the rings 0 and 1 is one"}
    }) {
        Part_graph           test;
        Geometry_graph_node& points = test.add("formula_points", {{"rows", entry.points}, {"count", 2}});
        Geometry_graph_node& part   = test.add(entry.type, entry.part);
        test.connect(points, part, 1);
        test.graph.evaluate();
        EXPECT_EQ(part.get_refused_parameters(), "") << entry.message;
        const std::vector<std::string> warnings = part.get_warnings();
        if (std::string_view{entry.message}.empty()) {
            EXPECT_TRUE(warnings.empty()) << warnings.front();
            EXPECT_EQ(part.get_output(0).get_part()->get_part_count(), 1u);
        } else {
            ASSERT_EQ(warnings.size(), 1u) << entry.message;
            EXPECT_NE(warnings.front().find(entry.message), std::string::npos) << warnings.front();
            EXPECT_EQ(part.get_output(0).get_part()->get_part_count(), 0u);
        }
    }
    for (const auto& [rows, parameters, message] : std::initializer_list<std::tuple<nlohmann::json, nlohmann::json, const char*>>{
        {{"1; 0", "0; -1", "-1; 0", "0; 1"}, nought,                              ""},
        {{"1; 0", "0; 1", "-1; 0", "0; -1"}, nought,                              "does not run counter-clockwise"},
        {{"1; 0", "0; -1", "-1; 0", "0; 1"}, {{"bore", 1.0f}},                    "The bore reaches the point 1"},
        {{"1; 0", "0; -1", "-1; 0", "0; 1"}, {{"bore", 0.0f}},                    "The bore has no radius"},
        {{"1; 0", "0; -1", "-1; 0", "0; 1"}, {{"low_y", 1.0f}, {"high_y", 0.0f}}, "The plate has no thickness"},
        {{"1; 0", "0; -1"},                  nought,                              "The outline has 2 points"}
    }) {
        Part_graph           test;
        Geometry_graph_node& part = test.add("bored_plate", parameters);
        test.connect(test.add("formula_profile", {{"rows", rows}}), part, 1);
        test.graph.evaluate();
        const std::vector<std::string> warnings = part.get_warnings();
        EXPECT_EQ(warnings.empty(), std::string_view{message}.empty()) << message;
        EXPECT_TRUE(warnings.empty() || (warnings.front().find(message) != std::string::npos)) << warnings.front();
    }
    // Lists of other lengths than the rings and the stations.
    Part_graph           test;
    Geometry_graph_node& points  = test.add("formula_points", {{"rows", box}, {"count", 3}});
    Geometry_graph_node& profile = test.add("formula_profile", {{"rows", {"0; i"}}, {"count", 4}});
    Geometry_graph_node& loft    = test.add("loft");
    Geometry_graph_node& two     = test.add("formula_points", {{"rows", {"0; 0; 1"}}, {"count", 2}});
    Geometry_graph_node& sweep   = test.add("sweep");
    test.connect(points,  loft,  1);
    test.connect(profile, loft,  3);
    test.connect(points,  sweep, 1);
    test.connect(two,     sweep, 2);
    test.graph.evaluate();
    ASSERT_EQ(loft.get_warnings().size(), 1u);
    EXPECT_TRUE(loft.get_warnings().front().starts_with("The profile has 4 points; it takes 3")) << loft.get_warnings().front();
    ASSERT_EQ(sweep.get_warnings().size(), 1u);
    EXPECT_TRUE(sweep.get_warnings().front().starts_with("2 sides for 12 centers")) << sweep.get_warnings().front();
    for (const nlohmann::json& bad : {
        nlohmann::json{{"ring_points", 2}}, nlohmann::json{{"first_end", "fan"}}, nlohmann::json{{"cells", "k"}}, nlohmann::json{{"hard_rings", "j"}}, nlohmann::json{{"hard_lines", "i"}},
        nlohmann::json{{"pieces", {{0, "k"}}}}, nlohmann::json{{"seam_point", -2}}, nlohmann::json{{"slot", -1}}, nlohmann::json{{"wrap", "open"}}
    }) {
        EXPECT_FALSE(loft.refuse_parameters(bad).empty()) << bad;
    }
    EXPECT_FALSE(sweep.refuse_parameters({{"cell", "mirrored"}}).empty());
}

TEST(Geometry_graph_parts, a_loft_takes_the_places_of_points_and_rings_and_the_slots_of_cells)
{
    const nlohmann::json rows{"a = 2 * pi * (j + 0.3 * i) / m", "(2 - i * 0.5) * cos(a); i; -(2 - i * 0.5) * sin(a)"};
    const nlohmann::json ends{{"ring_points", 5}, {"first_end", "point"}, {"last_end", "point"}, {"last_point", {0.0f, 3.0f, 0.0f}}, {"cells", "1"}, {"first_slot", 1}, {"last_slot", 2}, {"slot", 3}, {"seam_point", 0}};
    Loft_case            loft;
    Geometry_graph_node& rings  = loft.add_rings(rows, 3, 5);
    Geometry_graph_node& part   = loft.test.add("loft", ends);
    Geometry_graph_node& shares = loft.test.add("formula_points", {{"rows", {"i / 5 + 0.05 * (i % 2); 9; 9"}}, {"count", 5}});
    Geometry_graph_node& places = loft.test.add("formula_points", {{"rows", {"2 * i; 0; 0", "if eq(i, 2): -7; 0; 0", "if eq(i, 2): 9; 0; 0"}}, {"count", 3}});
    Geometry_graph_node& slots  = loft.test.add("formula_points", {{"rows", {"select(eq(j, 1), 4 + i, -1); 0; 0"}}, {"count", 4}, {"around", 5}}); // two bands and two ends
    loft.test.connect(rings,  part, 1);
    loft.test.connect(slots,  part, 10);
    loft.test.connect(shares, part, 11);
    loft.test.connect(places, part, 12);
    const Bits                   bits   = loft.run(part);
    const std::vector<glm::vec3> points = positions_of(rings);
    const std::vector<float>     point_s{0.0f, 0.25f, 0.4f, 0.65f, 0.8f};
    const std::vector<float>     ring_t {0.0f, 2.0f, 4.0f};
    const std::vector<float>     end_t  {-7.0f, 9.0f};
    const std::vector<uint32_t>  cell_slots    {3, 4, 3, 3, 3, 3, 5, 3, 3, 3};
    const std::vector<uint32_t>  end_cell_slots{1, 6, 1, 1, 1, 2, 7, 2, 2, 2};
    const auto make = [&](const editor::Kit_loft& expected) { return build([&expected](Kit_mesh_builder& builder) { static_cast<void>(editor::add_loft(builder, expected)); }); };
    editor::Kit_loft expected{
        .points = points, .point_count = 5, .first_end = editor::Kit_loft_end::fan, .last_end = editor::Kit_loft_end::fan, .last_point = glm::vec3{0.0f, 3.0f, 0.0f},
        .cell = editor::Kit_loft_cell::diagonal_a, .cell_slots = cell_slots, .end_cell_slots = end_cell_slots, .point_s = point_s, .ring_t = ring_t, .end_t = end_t
    };
    EXPECT_EQ(bits, make(expected));

    // The shares of all rings, and the slots of the bands alone.
    Loft_case            measured;
    Geometry_graph_node& same = measured.add_rings(rows, 3, 5);
    Geometry_graph_node& all  = measured.test.add("loft", ends);
    all.read_parameters({{"around", "all_rings"}});
    Geometry_graph_node& bands = measured.test.add("formula_points", {{"rows", {"select(eq(j, 1), 4 + i, -1); 0; 0"}}, {"count", 2}, {"around", 5}});
    measured.test.connect(same,  all, 1);
    measured.test.connect(bands, all, 10);
    std::vector<float>          ring_shares;
    const std::vector<uint32_t> end_slots{1, 2};
    editor::get_kit_ring_shares(points, 5, ring_shares);
    expected.point_s        = ring_shares;
    expected.ring_t         = {};
    expected.end_t          = {};
    expected.end_slots      = end_slots;
    expected.end_cell_slots = {};
    EXPECT_EQ(measured.run(all), make(expected));
}

TEST(Geometry_graph_parts, lists_that_do_not_fit_a_loft_are_refused)
{
    for (const auto& [slot, rows, count, message] : std::initializer_list<std::tuple<std::size_t, const char*, int, const char*>>{
        {10, "0; 0; 0",                   5,  "There are 5 cell slots; the bands have 4 cells and the ends in a point 4"},
        {10, "0; 0; 0",                   9,  "There are 9 cell slots"},
        {10, "16; 0; 0",                  4,  "The slot of a cell is no whole number from -1 to 15"},
        {10, "0.5; 0; 0",                 4,  "The slot of a cell is no whole number"},
        {10, "-2; 0; 0",                  8,  "The slot of a cell is no whole number"},
        {10, "1e30; 0; 0",                8,  "The slot of a cell is no whole number"},
        {10, "1 / i; 0; 0",               4,  "The cell slots have no points"}, // nor has a list with a value that is not finite
        {10, "0; 0; 0",                   0,  "The cell slots have no points"},
        {11, "i / 3; 0; 0",               3,  "There are 3 point places; a ring has 4 points"},
        {11, "0.5; 0; 0",                 4,  "The place 0.5 of the point 1 is not past"},
        {11, "i / 3; 0; 0",               4,  "The point places go from 0 to 1"},
        {12, "i; 0; 0",                   3,  "There are 3 ring places; it takes 2, and 2 more"},
        {12, "-i; 0; 0",                  2,  "The place -1 of the ring 1 is before"},
        {12, "i; 0; 0",                   2,  ""},
        {12, "i; 0; 0",                   4,  ""},
        {12, "0; 0; 0",                   2,  ""}
    }) {
        Part_graph           test;
        Geometry_graph_node& points = test.add("formula_points", {{"rows", {"1; i; -1", "-1; i; -1", "-1; i; 1", "1; i; 1"}}, {"count", 2}});
        Geometry_graph_node& list   = test.add("formula_points", {{"rows", {rows}}, {"count", count}});
        Geometry_graph_node& part   = test.add("loft", {{"last_end", "point"}, {"last_point", {0.0f, 2.0f, 0.0f}}});
        test.connect(points, part, 1);
        test.connect(list,   part, slot);
        test.graph.evaluate();
        const std::vector<std::string> warnings = part.get_warnings();
        ASSERT_EQ(warnings.size(), std::string_view{message}.empty() ? 0u : 1u) << rows << " " << message << (warnings.empty() ? "" : warnings.front());
        EXPECT_TRUE(warnings.empty() || warnings.front().starts_with(message)) << warnings.front();
        EXPECT_EQ(part.get_output(0).get_part()->get_part_count(), warnings.empty() ? 1u : 0u);
    }
}

TEST(Geometry_graph_parts, a_linked_profile_without_an_output_is_refused)
{
    constexpr std::size_t c_centers_slot = 1;
    for (const auto& [type, rows, profile_slot] : {
        std::tuple{"loft",  nlohmann::json{"1; i; -1", "-1; i; -1", "-1; i; 1", "1; i; 1"}, std::size_t{3}},
        std::tuple{"sweep", nlohmann::json{"i; 0; 0"},                                      std::size_t{7}}
    }) {
        Part_graph           test;
        Geometry_graph_node& points  = test.add("formula_points", {{"rows", rows}, {"count", 2}});
        Geometry_graph_node& profile = test.add("formula_profile", {{"rows", {"1 / i; 0"}}, {"count", 2}});
        Geometry_graph_node& part    = test.add(type, (std::string_view{type} == "sweep") ? nlohmann::json{{"side_scale", -0.1f}} : nlohmann::json::object());
        test.connect(points,  part, c_centers_slot);
        test.connect(profile, part, profile_slot);
        test.graph.evaluate();
        EXPECT_FALSE(profile.get_output(0).has_value());
        EXPECT_EQ(part.get_warnings(), std::vector<std::string>{"The profile has no output"}) << type;
        EXPECT_EQ(part.get_output(0).get_part()->get_part_count(), 0u);
    }
}

// A turn in place: the section goes on, its center does not, so the middle gives the texture no length.
TEST(Geometry_graph_parts, a_sweep_that_turns_in_place_does_not_measure_its_middle)
{
    for (const auto& [along, message] : {std::pair{"middle", "The centers 1 and 2 are one, counted from 0"}, std::pair{"longest_cell", ""}}) {
        Part_graph           test;
        Geometry_graph_node& centers = test.add("formula_points",  {{"rows", {"0; 0; max(1 - i, 0)"}},        {"count", 5}});
        Geometry_graph_node& sides   = test.add("formula_points",  {{"rows", {"cos(i / 4); 0; -sin(i / 4)"}}, {"count", 5}});
        Geometry_graph_node& section = test.add("formula_profile", {{"rows", {"1; -1", "1; 1", "2; 1", "2; -1"}}});
        Geometry_graph_node& part    = test.add("sweep", {{"up", {0.0f, 1.0f, 0.0f}}, {"along", along}});
        test.connect(centers, part, 1);
        test.connect(sides,   part, 2);
        test.connect(section, part, 4);
        test.graph.evaluate();
        const std::vector<std::string> warnings = part.get_warnings();
        EXPECT_EQ(warnings.empty(), std::string_view{message}.empty()) << along;
        EXPECT_TRUE(warnings.empty() || warnings.front().starts_with(message)) << warnings.front();
        EXPECT_EQ(part.get_output(0).get_part()->get_part_count(), warnings.empty() ? 1u : 0u);
    }
}

// Relief of a panel: a grid of 3 by 3 points, front and back in turn, whose middle lies behind the face.
TEST(Geometry_graph_parts, faces_share_points_and_weld_to_faces_of_another_map)
{
    const auto position = [](const int k) {
        const int   x = k % 3;
        const int   y = k / 3;
        const float z = ((x == 1) && (y == 1)) ? 0.25f : 0.5f;
        return glm::vec3{0.75f * static_cast<float>(x) - 0.5f, 0.5f * static_cast<float>(y), z};
    };
    Loft_case            faces;
    Geometry_graph_node& points = faces.test.add("formula_points", {{"count", 9}, {"rows", {
        "int x = i % 3", "int y = floor(i / 3)", "z = select(eq(i, 4), 0.25, 0.5)", "0.75 * x - 0.5; 0.5 * y; z", "0.75 * x - 0.5; 0.5 * y; -z"
    }}});
    Geometry_graph_node& toward = faces.test.add("frame", {{"form", 1}, {"direction", {0.0f, 0.0f, 1.0f}}});
    Geometry_graph_node& skin   = faces.test.add("faces", {{"map", "projected"}, {"slot", 1}, {"count", 4}, {"rows", {
        "int a = 2 * (i % 2) + 6 * floor(i / 2)", "int s = select(eq(i, 3), 2, -1)",
        "if ne(i % 3, 0): a; a + 2; a + 6", "if ne(i % 3, 0): a + 2; a + 8; a + 6", "if eq(i % 3, 0): slot s: a; a + 2; a + 8", "if eq(i % 3, 0): slot s: a; a + 8; a + 6",
        "if ne(i % 3, 0): a + 1; a + 7; a + 3", "if ne(i % 3, 0): a + 3; a + 7; a + 9", "if eq(i % 3, 0): slot s: a + 1; a + 9; a + 3", "if eq(i % 3, 0): slot (s): a + 1; a + 7; a + 9"
    }}});
    Geometry_graph_node& rim    = faces.test.add("faces", {{"edges", "around_faces"}, {"count", 2}, {"rows", {
        "2 * i + 2; 2 * i; 2 * i + 1; 2 * i + 3", "6 * i + 10; 6 * i + 4; 6 * i + 5; 6 * i + 11",
        "2 * i + 12; 2 * i + 14; 2 * i + 15; 2 * i + 13", "6 * i; 6 * i + 6; 6 * i + 7; 6 * i + 1"
    }}});
    Geometry_graph_node& weld   = faces.test.add("weld");
    faces.test.connect(points, skin, 1);
    faces.test.connect(points, rim,  1);
    faces.test.connect(toward, skin, 3);
    faces.test.connect(skin,   weld, 0);
    faces.test.connect(rim,    weld, 0);
    const Bits bits = faces.run(weld);
    EXPECT_EQ(skin.get_warnings(), std::vector<std::string>{});
    EXPECT_EQ(rim .get_warnings(), std::vector<std::string>{});
    EXPECT_EQ(bits, build([&position](Kit_mesh_builder& builder) {
        for (int k = 0; k < 9; ++k) {
            const glm::vec3 p = position(k);
            static_cast<void>(builder.add_vertex(p));
            static_cast<void>(builder.add_vertex(glm::vec3{p.x, p.y, -p.z}));
        }
        const uint32_t first = builder.get_facet_count();
        for (uint32_t i = 0; i < 4; ++i) {
            const uint32_t a = (2 * (i % 2)) + (6 * (i / 2));
            builder.set_slot((i == 3) ? 2 : 1);
            if ((i % 3) != 0) {
                builder.add_triangle(a,     a + 2, a + 6);
                builder.add_triangle(a + 2, a + 8, a + 6);
                builder.add_triangle(a + 1, a + 7, a + 3);
                builder.add_triangle(a + 3, a + 7, a + 9);
            } else {
                builder.add_triangle(a,     a + 2, a + 8);
                builder.add_triangle(a,     a + 8, a + 6);
                builder.add_triangle(a + 1, a + 9, a + 3);
                builder.add_triangle(a + 1, a + 7, a + 9);
            }
        }
        builder.map_projected_sides(first, editor::Kit_texture_frame{.x_axis = {0.0f, 0.0f, 1.0f}});
        builder.set_slot(0);
        const uint32_t walls = builder.get_facet_count();
        const auto add_wall = [&builder](const uint32_t from, const uint32_t to) {
            builder.add_quad(to, from, from + 1, to + 1);
            builder.add_hard_edge(from, to);
            builder.add_hard_edge(from + 1, to + 1);
        };
        for (uint32_t i = 0; i < 2; ++i) {
            add_wall(2 * i, (2 * i) + 2);
            add_wall((6 * i) + 4, (6 * i) + 10);
            add_wall((2 * i) + 14, (2 * i) + 12);
            add_wall((6 * i) + 6, 6 * i);
        }
        builder.map_planar(walls, editor::Kit_texture_frame{});
        builder.add_hard_creases(walls);
        // The corners join walls of one part that add_hard_creases() sees; the walls of one plane share no hard edge.
        builder.add_hard_edges_by_angle(first, editor::c_kit_default_hard_edge_degrees);
    }));
}

// Two rings of six points: walls that are given their coordinates around, an end of its own map, and a hard edge.
TEST(Geometry_graph_parts, faces_take_given_coordinates_and_words_of_their_rows)
{
    const auto           angle = [](const uint32_t j) { return static_cast<float>(2.0 * 3.14159265358979323846 * j / 6.0); };
    Loft_case            faces;
    Geometry_graph_node& frame   = faces.test.add("frame", {{"form", 1}, {"origin", {0.5f, 1.0f, 0.25f}}, {"direction", {0.0f, 0.0f, -1.0f}}});
    Geometry_graph_node& points  = faces.add_rings({"a = 2 * pi * j / m", "cos(a); i; -sin(a)"}, 2, 6);
    Geometry_graph_node& texture = faces.add_rings({"j; 1 - i; 0"}, 2, 6);
    Geometry_graph_node& part    = faces.test.add("faces", {{"map", "given"}, {"s_period", 6.0f}, {"t_period", 1.0f}, {"slot", 3}, {"around", 6}, {"rows", {
        "int next = (j + 1) % m", "j; next; next + m; j + m", "if eq(j, 0): planar 5; 4; 3; 2; 1; 0", "if eq(j, 0): 0 + first_ring; 7; 8; 9; 10; 11", "hard j; next", "if eq(j, 2): hard j; j + m; next + m"
    }}, {"inputs", {{{"name", "first_ring"}, {"type", "int"}, {"value", 6}}}}});
    faces.test.connect(frame,   part, 0);
    faces.test.connect(points,  part, 1);
    faces.test.connect(texture, part, 2);
    faces.test.graph.evaluate();
    ASSERT_EQ(part.get_warnings().size(), 1u); // the given coordinates of the end span more than half the period
    EXPECT_NE(part.get_warnings().front().find("The facet of the row 4 at i = 0, j = 0 spans"), std::string::npos) << part.get_warnings().front();
    part.read_parameters({{"rows", {
        "int next = (j + 1) % m", "j; next; next + m; j + m", "if eq(j, 0): planar 5; 4; 3; 2; 1; 0", "if eq(j, 0): first_edge first_ring; 7; 8; 9; 10; 11", "hard j; next", "if eq(j, 2): hard j; j + m; next + m"
    }}});
    const Bits bits = faces.run(part);
    EXPECT_EQ(bits, build([&angle](Kit_mesh_builder& builder) {
        const Kit_frame place = editor::make_kit_frame_turned(glm::vec3{0.5f, 1.0f, 0.25f}, glm::vec3{0.0f, 0.0f, -1.0f});
        for (uint32_t i = 0; i < 2; ++i) {
            for (uint32_t j = 0; j < 6; ++j) {
                static_cast<void>(builder.add_vertex(
                    place.at(glm::vec3{static_cast<float>(std::cos(static_cast<double>(angle(j)))), static_cast<float>(i), static_cast<float>(-std::sin(static_cast<double>(angle(j))))}),
                    glm::vec2{static_cast<float>(j), 1.0f - static_cast<float>(i)}
                ));
            }
        }
        builder.set_slot(3);
        {
            const editor::Kit_texture_scope scope{builder, 6.0f, editor::Kit_texture_kind::metric, 1.0f};
            for (uint32_t j = 0; j < 6; ++j) {
                builder.add_quad(j, (j + 1) % 6, ((j + 1) % 6) + 6, j + 6);
            }
        }
        const std::array<uint32_t, 6> low {5, 4, 3, 2, 1, 0};
        const std::array<uint32_t, 6> high{6, 7, 8, 9, 10, 11};
        const uint32_t end = builder.get_facet_count();
        builder.add_polygon(low);
        builder.map_planar(end, editor::Kit_texture_frame{.origin = place.origin, .x_axis = place.x, .up_axis = place.y});
        builder.add_polygon(high);
        builder.map_first_edge(end + 1);
        builder.add_hard_loop(0, 6);
        builder.add_hard_edge(2, 8);
        builder.add_hard_edge(8, 9);
        builder.add_hard_edges_by_angle(0, editor::c_kit_default_hard_edge_degrees);
    }));
}

// A cube with one edge named hard: by_angle hardens the sharp edges that reach it, named that one alone.
TEST(Geometry_graph_parts, named_edges_alone_are_hard)
{
    const nlohmann::json sides{"int next = (i + 1) % 4", "i; next; next + 4; i + 4"};
    const nlohmann::json ends {"if eq(i, 3): 3; 2; 1; 0", "if eq(i, 3): 4; 5; 6; 7"};
    const nlohmann::json hard {"if eq(i, 3): hard 0; 1"};
    const auto join = [](const std::initializer_list<nlohmann::json> lists) {
        nlohmann::json rows = nlohmann::json::array();
        for (const nlohmann::json& list : lists) {
            rows.insert(rows.end(), list.begin(), list.end());
        }
        return rows;
    };
    const auto add_faces = [](Loft_case& cube, Geometry_graph_node& points, const nlohmann::json& rows, const char* const edges) -> Geometry_graph_node& {
        Geometry_graph_node& faces = cube.test.add("faces", {{"edges", edges}, {"count", 4}, {"rows", rows}});
        cube.test.connect(points, faces, 1);
        return faces;
    };
    const auto add_points = [](Loft_case& cube) -> Geometry_graph_node& {
        return cube.add_rings({"a = pi * (j + 0.5) / 2", "cos(a); i; -sin(a)"}, 2, 4);
    };
    Bits expected;
    const auto run_faces = [&](const char* const edges) {
        Loft_case            cube;
        Geometry_graph_node& points = add_points(cube);
        const Bits           bits   = cube.run(add_faces(cube, points, join({sides, ends, hard}), edges));
        expected = build([&points](Kit_mesh_builder& builder) {
            for (const glm::vec3& point : positions_of(points)) {
                static_cast<void>(builder.add_vertex(point));
            }
            for (uint32_t i = 0; i < 4; ++i) {
                builder.add_quad(i, (i + 1) % 4, ((i + 1) % 4) + 4, i + 4);
            }
            builder.add_quad(3, 2, 1, 0);
            builder.add_quad(4, 5, 6, 7);
            builder.map_planar(0, editor::Kit_texture_frame{});
            builder.add_hard_edge(0, 1);
        });
        return bits;
    };
    EXPECT_EQ(run_faces("named"),        expected);
    EXPECT_NE(run_faces("by_angle"),     expected);
    EXPECT_NE(run_faces("around_faces"), expected);

    // The same cube of two parts: the weld and its parts each add no edge.
    const auto run_weld = [&](const char* const part_edges, const nlohmann::json& weld_parameters) {
        Loft_case            cube;
        Geometry_graph_node& points = add_points(cube);
        Geometry_graph_node& weld   = cube.test.add("weld", weld_parameters);
        cube.test.connect(add_faces(cube, points, join({sides, hard}), part_edges), weld, 0);
        cube.test.connect(add_faces(cube, points, ends,                part_edges), weld, 0);
        return cube.run(weld);
    };
    EXPECT_EQ(run_weld("named",    {{"edges", "named"}}), expected);
    EXPECT_NE(run_weld("by_angle", {{"edges", "named"}}), expected);
    const Bits by_angle = run_weld("named", {{"edges", "by_angle"}});
    EXPECT_NE(by_angle, expected);
    EXPECT_EQ(run_weld("named", nlohmann::json::object()), by_angle); // a file from before the field

    Part_graph           test;
    Geometry_graph_node& weld = test.add("weld", {{"edges", "named"}});
    for (const nlohmann::json& edges : {nlohmann::json("around_faces"), nlohmann::json(1), nlohmann::json(nullptr)}) {
        EXPECT_TRUE(weld.refuse_parameters({{"edges", edges}}).starts_with("'edges' must be one of by_angle, named, not ")) << edges;
        weld.read_parameters({{"edges", edges}});
        EXPECT_EQ(nlohmann::json::parse(weld.dump_parameters()).at("edges"), "named") << edges; // kept
    }
}

TEST(Geometry_graph_parts, faces_that_make_no_part_say_which_row)
{
    const auto           rows   = [](const std::initializer_list<const char*> texts) { return nlohmann::json(std::vector<std::string>{texts.begin(), texts.end()}); };
    const nlohmann::json quad   = rows({"0; 1; 2; 3"});
    const nlohmann::json square = {"0; 0; 0", "1; 0; 0", "1; 1; 0", "0; 1; 0"};
    for (const auto& [points, parameters, message] : std::initializer_list<std::tuple<nlohmann::json, nlohmann::json, const char*>>{
        {square,                                       {{"rows", quad}},                                      ""},
        {square,                                       {{"rows", rows({"0; 1; 2", "0; 2; i + 3"})}, {"count", 2}},  "The facet of the row 2 at i = 1, j = 0 has the point 4 of 4"},
        {square,                                       {{"rows", rows({"0; 1; 2", "0; 2; -1"})}},                   "the row 2 gives the point -1 at i = 0"},
        {square,                                       {{"rows", rows({"0; 1; 0 / 0"})}},                           "the row 1 gives the point"},
        {square,                                       {{"rows", rows({"0; 1; 2; 1"})}},                            "has the point 1 twice"},
        {{"0; 0; 0", "1; 0; 0", "1; 1; 0.1", "0; 1; 0"}, {{"rows", quad}},                                    "is not flat"},
        {{"0; 0; 0", "1; 0; 0", "2; 0; 0"},            {{"rows", rows({"0; 1; 2"})}},                               "has no area"},
        {{"0; 0; 0", "1; 0; 0", "0.2; 0.2; 0", "0; 1; 0"}, {{"rows", quad}},                                  "a corner at the point 2 that is straight or points inward"},
        {square,                                       {{"rows", rows({"0; 1; 2", "hard 0; 7"})}},                  "The hard edge of the row 2 at i = 0, j = 0 has the point 7 of 4"},
        {square,                                       {{"rows", rows({"0; 1; 2", "hard 1; 1"})}},                  "The hard edge of the row 2 at i = 0, j = 0 has the point 1 twice"},
        {square,                                       {{"rows", rows({"0; 1; 2", "hard 2; 0"})}},                  ""},
        {square,                                       {{"rows", rows({"0; 1; 2; 3", "hard 0; 1", "hard 1; 2; 0"})}}, "The hard edge of the row 3 at i = 0, j = 0 goes from the point 2 to 0, which is no edge of a facet"},
        {square,                                       {{"rows", rows({"0; 1; 2", "if eq(i, 1): hard 2; 3"})}, {"count", 2}}, "The hard edge of the row 2 at i = 1, j = 0 goes from the point 2 to 3, which is no edge of a facet"},
        {square,                                       {{"rows", quad}, {"count", 0}},                        "The rows give no facet"},
        {square,                                       {{"rows", quad}, {"map", "given"}},                    "none are linked"},
        {square,                                       {{"rows", rows({"0; 1; 2", "slot i + 16: 0; 1; 2"})}},                  "the row 2 gives the slot 16"}
    }) {
        Part_graph           test;
        Geometry_graph_node& part = test.add("faces");
        EXPECT_EQ(part.refuse_parameters(parameters), "") << message;
        part.read_parameters(parameters);
        test.connect(test.add("formula_points", {{"rows", points}}), part, 1);
        test.graph.evaluate();
        const std::vector<std::string> warnings = part.get_warnings();
        EXPECT_EQ(warnings.empty(), std::string_view{message}.empty()) << message;
        EXPECT_TRUE(warnings.empty() || (warnings.front().find(message) != std::string::npos)) << warnings.front();
        EXPECT_EQ(part.get_output(0).get_part()->get_part_count(), warnings.empty() ? 1u : 0u);
    }
    Part_graph           test;
    Geometry_graph_node& part = test.add("faces");
    test.graph.evaluate();
    EXPECT_EQ(part.get_warnings(), std::vector<std::string>{"The faces have no points"});
    for (const auto& [parameters, message] : std::initializer_list<std::pair<nlohmann::json, const char*>>{
        {{{"rows", rows({"0; 1"})}},                                                     "'0; 1' is not 'a; b; c'"},
        {{{"rows", rows({"hard 1"})}},                                                   "'hard 1' is not 'a; b; c'"},
        {{{"rows", rows({"flat 0; 1; 2"})}},                                             "in 'flat 0'"},
        {{{"rows", rows({"slot = 1", "0; 1; 2"})}},                                      "'slot' is a word of the rows"},
        {{{"rows", rows({"slot 1; 0; 1; 2"})}},                                          "no ':' after its slot"},
        {{{"rows", rows({"hard = 1"})}},                                                 "'hard' is a word of the rows"},
        {{{"rows", rows({"0; 1; 2"})}, {"inputs", {{{"name", "planar"}, {"value", 1.0f}}}}},              "'planar' is a word of the rows"},
        {{{"rows", rows({"0; 1; 2"})}, {"inputs", {{{"name", "frame"}, {"value", 1.0f}}}}},               "'frame' is an input the node has"},
        {{{"map", "around"}},                                                      "'map' must be one of planar"},
        {{{"edges", "sharp"}},                                                     "'edges' must be one of by_angle, around_faces, named"},
        {{{"count", 5000}},                                                        "'count' must be from 0 to 4096"},
        {{{"slot", 16}},                                                           "'slot' must be from 0 to 15"},
        {{{"no_such_field", 1}},                                                   "there is no field 'no_such_field'"}
    }) {
        EXPECT_NE(part.refuse_parameters(parameters).find(message), std::string::npos) << parameters << part.refuse_parameters(parameters);
    }
}

// A drag moves the points and not the rows: the facets of the last run stay, and one with other values does not.
TEST(Geometry_graph_parts, faces_run_their_rows_again_only_for_other_values)
{
    Part_graph           test;
    Geometry_graph_node& points = test.add("formula_points", {{"rows", {"0; 0; 0", "wide; 0; 0", "wide; 1; 0", "0; 1; 0"}}, {"inputs", {{{"name", "wide"}, {"value", 1.0f}}}}});
    Geometry_graph_node& wide   = test.add("float",   {{"value", 1.0f}});
    Geometry_graph_node& last   = test.add("integer", {{"value", 2}});
    Geometry_graph_node& part   = test.add("faces",   {{"rows", {"0; 1; last"}}, {"inputs", {{{"name", "last"}, {"type", "int"}}}}});
    test.connect(wide,   points, 4);
    test.connect(points, part,   1);
    test.connect(last,   part,   9);
    const auto get_positions = [&part]() {
        Kit_mesh_builder builder;
        editor::run_kit_part_list(*part.get_output(0).get_part(), builder);
        return builder.get_positions();
    };
    // A run of the rows makes a list of its own; the parts are kept, so that no two lists have one address.
    std::vector<std::shared_ptr<const editor::Kit_part_list>> parts;
    const auto get_facets = [&part, &parts]() {
        parts.push_back(part.get_output(0).get_part());
        const editor::Kit_part_list::Part& made = std::get<editor::Kit_part_list::Part>(parts.back()->get_content());
        return &dynamic_cast<const editor::Kit_faces_part&>(*made.block).get_facets();
    };
    test.graph.evaluate();
    const editor::Kit_facet_list* const facets = get_facets();
    EXPECT_EQ(get_positions(), (std::vector<glm::vec3>{{0.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 0.0f}}));
    wide.read_parameters({{"value", 3.0f}});
    test.graph.evaluate();
    EXPECT_EQ(get_positions(), (std::vector<glm::vec3>{{0.0f, 0.0f, 0.0f}, {3.0f, 0.0f, 0.0f}, {3.0f, 1.0f, 0.0f}}));
    EXPECT_EQ(get_facets(), facets);
    last.read_parameters({{"value", 3}});
    test.graph.evaluate();
    EXPECT_EQ(get_positions(), (std::vector<glm::vec3>{{0.0f, 0.0f, 0.0f}, {3.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}})); // unused points stay out
    EXPECT_NE(get_facets(), facets);
}

// add_beam() between two points is a box in its frame.
TEST(Geometry_graph_parts, a_box_in_a_beam_frame_is_a_beam)
{
    for (const glm::vec3& along : {glm::vec3{1.0f, 0.5f, -0.75f}, glm::vec3{-0.02f, 2.0f, 0.05f}, glm::vec3{0.0f, -1.0f, 0.0f}}) {
        const glm::vec3      from{0.25f, 0.5f, -1.0f};
        Part_graph           test;
        Geometry_graph_node& frame = test.add("frame", {{"form", 6}, {"origin", {from.x, from.y, from.z}}, {"direction", {along.x, along.y, along.z}}});
        Geometry_graph_node& box   = test.add("box", {{"lo", {0.0f, -0.1f, -0.05f}}, {"hi", {glm::length(along), 0.1f, 0.05f}}, {"map_mode", "along"}, {"map_axis", "x"}});
        Geometry_graph_node& mesh  = test.add("part_to_geometry");
        test.connect(frame, box,  0);
        test.connect(box,   mesh, 0);
        test.graph.evaluate();
        Kit_mesh_builder builder;
        builder.add_beam(from, from + along, 0.1f, 0.2f);
        GEO::Mesh expected{3, true};
        builder.write(expected);
        const GEO::Mesh& made = mesh.get_output(0).get_geometry()->get_mesh();
        ASSERT_EQ(made.vertices.nb(), expected.vertices.nb());
        for (GEO::index_t vertex = 0; vertex < expected.vertices.nb(); ++vertex) {
            const GEO::vec3f a = erhe::geometry::get_pointf(expected.vertices, vertex);
            const GEO::vec3f b = erhe::geometry::get_pointf(made.vertices, vertex);
            EXPECT_LT(GEO::distance(a, b), 1.0e-5f) << vertex;
        }
    }
}

// The corner normals of a part's mesh fit it while its surface is the same; an operator gives another surface.
TEST(Geometry_graph_parts, the_corner_normals_show_until_the_surface_changes)
{
    using erhe::primitive::Normal_style;
    Part_graph           test;
    Geometry_graph_node& prism     = test.add("prism");
    Geometry_graph_node& mesh      = test.add("part_to_geometry");
    Geometry_graph_node& moved     = test.add("transform", {{"translation", {2.0f, 0.0f, 0.0f}}});
    Geometry_graph_node& passed    = test.add("passthrough");
    Geometry_graph_node& repeated  = test.add("repeat");
    Geometry_graph_node& realized  = test.add("realize");
    Geometry_graph_node& joined    = test.add("join");
    Geometry_graph_node& box       = test.add("mesh_box");
    Geometry_graph_node& mixed     = test.add("join");
    Geometry_graph_node& subdivided = test.add("subdivide");
    Geometry_graph_node& ball      = test.add("normalize");
    test.connect(prism,    mesh,       0);
    test.connect(mesh,     moved,      0);
    test.connect(moved,    passed,     0);
    test.connect(mesh,     repeated,   0);
    test.connect(repeated, realized,   0);
    test.connect(mesh,     joined,     0);
    test.connect(moved,    joined,     0);
    test.connect(mesh,     mixed,      0);
    test.connect(box,      mixed,      0);
    test.connect(mesh,     subdivided, 0);
    test.connect(mesh,     ball,       0);
    test.graph.evaluate();
    for (const Geometry_graph_node* const node : {&mesh, &moved, &passed, &realized, &joined}) {
        ASSERT_TRUE(node->get_output(0).get_geometry()) << node->get_name();
        EXPECT_EQ(node->get_output(0).normal_style, Normal_style::corner_normals) << node->get_name();
    }
    for (const Geometry_graph_node* const node : {&box, &mixed, &subdivided, &ball}) {
        ASSERT_TRUE(node->get_output(0).get_geometry()) << node->get_name();
        EXPECT_EQ(node->get_output(0).normal_style, Normal_style::point_normals) << node->get_name();
    }
}

TEST(Geometry_graph_parts, swapped_corners_give_the_same_box)
{
    Part_graph           test;
    Geometry_graph_node& box     = test.add("box", c_corners);
    Geometry_graph_node& swapped = test.add("box", {{"lo", c_corners["hi"]}, {"hi", c_corners["lo"]}});
    Geometry_graph_node& mesh    = test.add("part_to_geometry");
    Geometry_graph_node& other   = test.add("part_to_geometry");
    test.connect(box,     mesh,  0);
    test.connect(swapped, other, 0);
    test.graph.evaluate();
    EXPECT_FALSE(get_bits(mesh).empty());
    EXPECT_EQ(get_bits(other), get_bits(mesh));
}

TEST(Geometry_graph_parts, links_repeat_transform_and_switch_keep_the_order)
{
    Part_graph           test;
    Geometry_graph_node& first  = test.add("box", {{"lo", {-0.3f, 0.1f, -0.7f}}, {"hi", {0.9f, 1.3f, 0.2f}}, {"slot", 1}});
    Geometry_graph_node& second = test.add("box", {{"slot", 2}});
    Geometry_graph_node& step   = test.add("frame", {{"origin", {0.0f, 2.0f, 0.0f}}});
    Geometry_graph_node& repeat = test.add("repeat_part", {{"count", 3}});
    Geometry_graph_node& move   = test.add("transform_part", {{"translation", {5.0f, 0.0f, 0.0f}}});
    Geometry_graph_node& choice = test.add("switch_part", {{"index", 1}});
    Geometry_graph_node& mesh   = test.add("part_to_geometry");
    test.connect(second, repeat, 0); // the link order is the part order
    test.connect(first,  repeat, 0);
    test.connect(step,   repeat, 2);
    test.connect(repeat, move,   0);
    test.connect(first,  choice, 1);
    test.connect(move,   choice, 2);
    test.connect(choice, mesh,   0);
    test.connect(first,  mesh,   0);
    test.graph.evaluate();
    EXPECT_EQ(mesh.get_input(0).get_part()->get_part_count(), 7u);
    EXPECT_EQ(get_bits(mesh), build([](Kit_mesh_builder& builder) {
        for (int i = 0; i < 3; ++i) {
            const Kit_frame frame{.origin = glm::vec3{5.0f, 2.0f * static_cast<float>(i), 0.0f}};
            builder.set_slot(2);
            builder.add_box(frame, glm::vec3{-0.5f, 0.0f, -0.5f}, glm::vec3{0.5f, 1.0f, 0.5f});
            builder.set_slot(1);
            builder.add_box(frame, c_lo, c_hi);
        }
        builder.set_slot(1);
        builder.add_box(Kit_frame{}, c_lo, c_hi);
    }));
    choice.read_parameters({{"index", 0}});
    test.graph.evaluate();
    EXPECT_EQ(mesh.get_input(0).get_part()->get_part_count(), 2u);
}

TEST(Geometry_graph_parts, an_identity_transform_passes_the_list_through)
{
    Part_graph           test;
    Geometry_graph_node& box  = test.add("box");
    Geometry_graph_node& move = test.add("transform_part");
    test.connect(box, move, 0);
    test.graph.evaluate();
    EXPECT_TRUE(box.get_output(0).get_part());
    EXPECT_EQ(move.get_output(0).get_part(), box.get_output(0).get_part());
}

TEST(Geometry_graph_parts, what_makes_no_part_warns)
{
    Part_graph           test;
    Geometry_graph_node& box     = test.add("box");
    Geometry_graph_node& flat    = test.add("box", {{"hi", {0.5f, 0.0f, 0.5f}}});
    Geometry_graph_node& mirror  = test.add("transform_part", {{"scale", {-1.0f, 1.0f, 1.0f}}});
    Geometry_graph_node& many    = test.add("repeat_part", {{"count", static_cast<int>(editor::c_max_kit_part_count) + 1}});
    Geometry_graph_node& too_big = test.add("part_to_geometry");
    Geometry_graph_node& none    = test.add("part_to_geometry");
    test.connect(box,  mirror,  0);
    test.connect(box,  many,    0);
    test.connect(many, too_big, 0);
    test.graph.evaluate();
    for (Geometry_graph_node* const node : {&flat, &mirror}) {
        const std::shared_ptr<const editor::Kit_part_list> part = node->get_output(0).get_part();
        ASSERT_TRUE(part) << node->get_name();
        EXPECT_EQ(part->get_part_count(), 0u) << node->get_name();
        ASSERT_NE(part->get_refusal(), nullptr) << node->get_name();
        EXPECT_EQ(node->get_warnings(), std::vector<std::string>{*part->get_refusal()});
    }
    EXPECT_FALSE(too_big.get_output(0).has_value());
    EXPECT_EQ(too_big.get_warnings().size(), 1u);
    EXPECT_FALSE(none.get_output(0).has_value());
    EXPECT_TRUE(none.get_warnings().empty());
    EXPECT_TRUE(box.get_warnings().empty());
}

TEST(Geometry_graph_parts, a_part_links_to_a_part_alone)
{
    Part_graph           test;
    Geometry_graph_node& box     = test.add("box");
    Geometry_graph_node& realize = test.add("transform");
    EXPECT_EQ(test.graph.connect(&box.get_output_pins().at(0), &realize.get_input_pins().at(0)), nullptr);
}
