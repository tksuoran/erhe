#include "geometry_graph/test/group_instance.hpp"

#include "geometry_graph/geometry_graph_node.hpp"
#include "geometry_graph/geometry_graph_node_factory.hpp"
#include "level/kit_blocks.hpp"
#include "level/kit_geometry.hpp"
#include "level/kit_mesh_builder.hpp"
#include "level/kit_part_list.hpp"
#include "level/test/kit_mesh_bits.hpp"

#include "erhe_geometry/geometry.hpp"
#include "erhe_graph/link.hpp"
#include "erhe_graph/pin.hpp"

#include <geogram/mesh/mesh.h>
#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <functional>
#include <optional>
#include <string_view>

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
