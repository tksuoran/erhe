#include "geometry_graph/test/group_instance.hpp"

#include "geometry_graph/geometry_graph.hpp"
#include "geometry_graph/geometry_graph_node.hpp"
#include "geometry_graph/geometry_graph_node_factory.hpp"
#include "level/kit_blocks.hpp"
#include "level/kit_foliage.hpp"
#include "level/kit_geometry.hpp"
#include "level/kit_grid_solid.hpp"
#include "level/kit_leaf.hpp"
#include "level/kit_mesh_builder.hpp"
#include "level/kit_part_list.hpp"
#include "level/kit_profile.hpp"
#include "level/kit_rock.hpp"
#include "level/kit_rock_face.hpp"
#include "level/kit_rock_shaft.hpp"
#include "level/kit_shape_checks.hpp"
#include "level/test/kit_mesh_bits.hpp"

#include "erhe_geometry/geometry.hpp"
#include "erhe_graph/link.hpp"
#include "erhe_graph/pin.hpp"

#include <geogram/mesh/mesh.h>
#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>
#include <string>
#include <vector>

// The nodes of trees, leaves, rocks and wind (doc/editor/geometry_nodes.md "Trees, leaves, rocks and wind").
namespace {

using editor::Geometry_graph_node;
using editor::Kit_frame;
using editor::Kit_mesh_builder;
using editor::Kit_random;
using erhe::geometry::Attribute_descriptors;
using json = nlohmann::json;
using Bits = std::vector<uint32_t>;

class Nature_graph
{
public:
    ~Nature_graph() noexcept
    {
        for (const std::shared_ptr<Geometry_graph_node>& node : m_nodes) {
            graph.unregister_node(node.get());
        }
    }

    auto add(const std::string& type, const json& parameters = json::object()) -> Geometry_graph_node&
    {
        const std::shared_ptr<Geometry_graph_node> node = editor::make_geometry_graph_node(editor::test::get_empty_context(), type);
        node->read_parameters(parameters);
        EXPECT_EQ(node->get_refused_parameters(), "") << type;
        m_nodes.push_back(node);
        graph.register_node(node.get());
        return *node;
    }

    void connect(Geometry_graph_node& source, Geometry_graph_node& sink, const std::string_view pin)
    {
        for (erhe::graph::Pin& input : sink.get_input_pins()) {
            if (input.get_name() == pin) {
                ASSERT_NE(graph.connect(&source.get_output_pins().at(0), &input), nullptr) << pin;
                return;
            }
        }
        FAIL() << "no pin " << pin;
    }

    // The mesh of the part; its node has no warning.
    [[nodiscard]] auto run(Geometry_graph_node& part) -> std::shared_ptr<erhe::geometry::Geometry>
    {
        Geometry_graph_node& mesh = add("part_to_geometry");
        connect(part, mesh, "part");
        graph.evaluate();
        EXPECT_EQ(part.get_warnings(), std::vector<std::string>{});
        return mesh.get_output(0).get_geometry();
    }

    editor::Geometry_graph graph;

private:
    std::vector<std::shared_ptr<Geometry_graph_node>> m_nodes;
};

[[nodiscard]] auto build(const std::function<void(Kit_mesh_builder&)>& add) -> Bits
{
    Kit_mesh_builder builder;
    add(builder);
    erhe::geometry::Geometry geometry{"expected"};
    builder.write(geometry.get_mesh());
    editor::set_crease_corner_normals(geometry, editor::c_kit_default_hard_edge_degrees);
    return editor::kit_test::get_mesh_bits(geometry.get_mesh());
}

class Wind
{
public:
    glm::vec4 origin{0.0f};
    glm::vec4 axis  {0.0f};
    glm::vec4 leaf  {0.0f};
};

// Of each vertex; empty when the mesh has none.
[[nodiscard]] auto get_wind(GEO::Mesh& mesh) -> std::vector<Wind>
{
    std::vector<Wind> winds;
    if (!mesh.vertices.attributes().is_defined(Attribute_descriptors::s_wind_leaf.present_name)) {
        return winds;
    }
    const erhe::geometry::Attribute_present<GEO::vec4f> origin{mesh.vertices.attributes(), Attribute_descriptors::s_wind_branch_origin};
    const erhe::geometry::Attribute_present<GEO::vec4f> axis  {mesh.vertices.attributes(), Attribute_descriptors::s_wind_branch_axis};
    const erhe::geometry::Attribute_present<GEO::vec4f> leaf  {mesh.vertices.attributes(), Attribute_descriptors::s_wind_leaf};
    const auto to_glm = [](const std::optional<GEO::vec4f>& v) { return v.has_value() ? glm::vec4{v->x, v->y, v->z, v->w} : glm::vec4{0.0f}; };
    for (const GEO::index_t vertex : mesh.vertices) {
        winds.push_back(Wind{.origin = to_glm(origin.try_get(vertex)), .axis = to_glm(axis.try_get(vertex)), .leaf = to_glm(leaf.try_get(vertex))});
    }
    return winds;
}

const json      c_turned_frame{{"form", 1}, {"origin", {0.25f, 0.5f, -0.75f}}, {"direction", {0.6f, 0.0f, 0.8f}}};
const Kit_frame c_turned = editor::make_kit_frame_turned(glm::vec3{0.25f, 0.5f, -0.75f}, glm::vec3{0.6f, 0.0f, 0.8f});

const json c_box     {{"lo", {-0.1f, 0.0f, -0.1f}}, {"hi", {0.1f, 2.0f, 0.1f}}};
const json c_branch  {{"root", {0.0f, 0.0f, 0.0f}}, {"tip", {0.0f, 2.0f, 0.0f}}, {"phase", 0.25f}, {"flexibility", 0.5f}};
const json c_stations{{"rows", {{1.0f, 0.34f}, {0.82f, 0.72f}, {0.46f, 1.0f}}}};

} // anonymous namespace

TEST(Nature_nodes, each_piece_is_its_block_in_the_frame)
{
    class Case
    {
    public:
        const char*                            type;
        json                                   parameters;
        std::function<void(Kit_mesh_builder&)> add;
    };
    Kit_random drawn{7};
    drawn.skip(3);
    Kit_random streamed{7, "wind"};
    for (const Case& entry : {
        Case{"foliage_clump", {{"center", {1.0f, 2.0f, 0.5f}}, {"radii", {0.5f, 0.25f, 0.75f}}, {"carrier", {0.0f, 1.0f, 0.0f}}, {"detail", 1.5f}, {"base", "flat"}, {"seed", 7}, {"first_draw", 3}, {"slot", 2}},
            [drawn](Kit_mesh_builder& builder) {
                Kit_random random = drawn;
                editor::add_kit_foliage_clump(builder, c_turned, random, editor::Kit_foliage_clump{
                    .base = editor::Kit_clump_base::flat, .center = {1.0f, 2.0f, 0.5f}, .radii = {0.5f, 0.25f, 0.75f}, .carrier = {0.0f, 1.0f, 0.0f}, .detail = 1.5f
                });
            }},
        Case{"foliage_tier", {{"base", {0.0f, 2.0f, 0.5f}}, {"radius", 1.5f}, {"height", 1.25f}, {"droop", 0.25f}, {"phase", 0.75f}, {"seed", 7}, {"stream", "wind"}, {"slot", 2}},
            [streamed](Kit_mesh_builder& builder) {
                Kit_random random = streamed;
                editor::add_kit_foliage_tier(builder, c_turned, random, editor::Kit_foliage_tier{.base = {0.0f, 2.0f, 0.5f}, .radius = 1.5f, .height = 1.25f, .droop = 0.25f, .phase = 0.75f});
            }},
        Case{"trunk", {{"height", 3.0f}, {"radius", 0.25f}, {"bend", {0.5f, 0.0f, 0.25f}}, {"detail", 0.5f}, {"seed", 7}, {"first_draw", 3}, {"slot", 2}},
            [drawn](Kit_mesh_builder& builder) {
                Kit_random random = drawn;
                editor::add_kit_trunk(builder, c_turned, random, editor::Kit_trunk{.height = 3.0f, .radius = 0.25f, .bend = {0.5f, 0.0f, 0.25f}, .detail = 0.5f});
            }},
        Case{"limb", {{"start", {0.0f, 1.0f, 0.0f}}, {"elbow", {0.5f, 1.75f, 0.25f}}, {"end", {1.0f, 2.0f, 0.5f}}, {"start_radius", 0.25f}, {"sides", 7}, {"slot", 2}},
            [](Kit_mesh_builder& builder) {
                editor::add_kit_limb(builder, c_turned, editor::Kit_limb{
                    .centers = {glm::vec3{0.0f, 1.0f, 0.0f}, glm::vec3{0.5f, 1.75f, 0.25f}, glm::vec3{1.0f, 2.0f, 0.5f}}, .radii = {0.25f, 0.075f, 0.045f},
                    .side = editor::get_kit_limb_side(glm::vec3{0.0f, 1.0f, 0.0f}, glm::vec3{1.0f, 2.0f, 0.5f}), .sides = 7
                });
            }}
    }) {
        Nature_graph         test;
        Geometry_graph_node& frame = test.add("frame", c_turned_frame);
        Geometry_graph_node& piece = test.add(entry.type, entry.parameters);
        test.connect(frame, piece, "frame");
        const std::shared_ptr<erhe::geometry::Geometry> geometry = test.run(piece);
        ASSERT_TRUE(geometry) << entry.type;
        EXPECT_EQ(editor::kit_test::get_mesh_bits(geometry->get_mesh()), build([&entry](Kit_mesh_builder& builder) { builder.set_slot(2); entry.add(builder); })) << entry.type;
        const editor::Kit_mesh_report report = editor::check_kit_mesh(geometry->get_mesh());
        EXPECT_TRUE(report.is_valid()) << entry.type << ": " << editor::describe_kit_mesh_problem(report);
    }
}

TEST(Nature_nodes, a_rock_piece_is_its_block)
{
    Nature_graph         test;
    Geometry_graph_node& stations = test.add("profile", c_stations);
    Geometry_graph_node& frame    = test.add("frame", c_turned_frame);
    Geometry_graph_node& piece    = test.add("rock_piece", {{"origin", {1.0f, 0.0f, 0.5f}}, {"size", 1.5f}, {"turn", 0.5f}, {"roughness", 0.75f}, {"seed", 7}, {"first_draw", 3}});
    test.connect(stations, piece, "stations");
    test.connect(frame, piece, "frame");
    const std::shared_ptr<erhe::geometry::Geometry> geometry = test.run(piece);
    ASSERT_TRUE(geometry);
    const std::array<editor::Kit_rock_station, 3> given{{{0.34f, 1.0f}, {0.72f, 0.82f}, {1.0f, 0.46f}}};
    EXPECT_EQ(editor::kit_test::get_mesh_bits(geometry->get_mesh()), build([&given](Kit_mesh_builder& builder) {
        Kit_random random{7};
        random.skip(3);
        editor::add_kit_rock_piece(builder, c_turned, random, editor::Kit_rock_form{.stations = given}, editor::Kit_rock_piece{.origin = {1.0f, 0.0f, 0.5f}, .size = 1.5f, .turn = 0.5f, .roughness = 0.75f});
    }));
}

// The next draw of a node is the one its block leaves the seed at.
TEST(Nature_nodes, next_draw_is_after_the_last_one_of_the_block)
{
    const std::array<editor::Kit_rock_station, 3> stations{{{0.34f, 1.0f}, {0.72f, 0.82f}, {1.0f, 0.46f}}};
    for (int seed = 0; seed < 20; ++seed) {
        for (const float crown : {0.0f, 0.1f}) {
            Nature_graph         test;
            Geometry_graph_node& profile = test.add("profile", c_stations);
            Geometry_graph_node& piece   = test.add("rock_piece", {{"seed", seed}, {"first_draw", 5}, {"crown", crown}});
            test.connect(profile, piece, "stations");
            test.graph.evaluate();
            Kit_random random{seed};
            random.skip(5);
            Kit_mesh_builder builder;
            editor::add_kit_rock_piece(builder, Kit_frame{}, random, editor::Kit_rock_form{.stations = stations, .crown = crown}, editor::Kit_rock_piece{});
            Kit_random next{seed};
            next.skip(static_cast<uint64_t>(piece.get_output(1).get_int(-1)));
            EXPECT_EQ(next.next_u32(), random.next_u32()) << seed;
        }
    }
    const auto expect_count = [](const char* const type, const std::function<void(Kit_mesh_builder&, Kit_random&)>& add) {
        Nature_graph         test;
        Geometry_graph_node& piece = test.add(type, {{"seed", 7}, {"first_draw", 5}});
        test.graph.evaluate();
        Kit_random random{7};
        random.skip(5);
        Kit_mesh_builder builder;
        add(builder, random);
        Kit_random next{7};
        next.skip(static_cast<uint64_t>(piece.get_output(1).get_int(-1)));
        EXPECT_EQ(next.next_u32(), random.next_u32()) << type;
    };
    expect_count("foliage_clump", [](Kit_mesh_builder& builder, Kit_random& random) { editor::add_kit_foliage_clump(builder, Kit_frame{}, random, editor::Kit_foliage_clump{}); });
    expect_count("foliage_tier",  [](Kit_mesh_builder& builder, Kit_random& random) { editor::add_kit_foliage_tier (builder, Kit_frame{}, random, editor::Kit_foliage_tier{}); });
    expect_count("trunk",         [](Kit_mesh_builder& builder, Kit_random& random) { editor::add_kit_trunk        (builder, Kit_frame{}, random, editor::Kit_trunk{}); });
}

TEST(Nature_nodes, a_leaf_is_its_block_and_turns_with_its_frame)
{
    for (const auto& [section, value] : {std::pair{"flat", editor::Kit_leaf_section::flat}, std::pair{"folded", editor::Kit_leaf_section::folded}, std::pair{"thick", editor::Kit_leaf_section::thick}}) {
        const json parameters{{"section", section}, {"flutters", "along"}, {"flutter", 0.75f}, {"roll", 0.25f}, {"across", 2}};
        Nature_graph         test;
        Geometry_graph_node& leaf     = test.add("leaf", parameters);
        const std::shared_ptr<erhe::geometry::Geometry> geometry = test.run(leaf);
        ASSERT_TRUE(geometry);
        const editor::Kit_leaf_section kind = value;
        EXPECT_EQ(editor::kit_test::get_mesh_bits(geometry->get_mesh()), build([kind](Kit_mesh_builder& builder) {
            GEO::Mesh scratch{3, true};
            editor::add_leaf(builder, editor::Kit_leaf{
                .spine = {glm::vec3{0.0f}, glm::vec3{0.3f, 0.3f, 0.0f}, glm::vec3{0.7f, 0.4f, 0.0f}, glm::vec3{1.0f, 0.2f, 0.0f}}, .section = kind, .roll = 0.25f, .across = 2,
                .leaf_x = editor::Kit_leaf_x::along, .tip_x = 0.75f
            }, scratch);
        })) << section;

        // On its side, where the up of the piece is another than that of the leaf.
        Geometry_graph_node& lying = test.add("transform_part", {{"rotation", {90.0f, 0.0f, 0.0f}}, {"translation", {0.0f, 1.0f, 0.0f}}});
        test.connect(leaf, lying, "in");
        const std::shared_ptr<erhe::geometry::Geometry> moved = test.run(lying);
        ASSERT_EQ(moved->get_mesh().vertices.nb(), geometry->get_mesh().vertices.nb());
        for (const GEO::index_t vertex : geometry->get_mesh().vertices) {
            const GEO::vec3f p = erhe::geometry::get_pointf(geometry->get_mesh().vertices, vertex);
            const GEO::vec3f q = erhe::geometry::get_pointf(moved->get_mesh().vertices, vertex);
            EXPECT_NEAR(q.x, p.x, 1e-6f);
            EXPECT_NEAR(q.y, 1.0f - p.z, 1e-6f);
            EXPECT_NEAR(q.z, p.y, 1e-6f);
        }
    }
}

TEST(Nature_nodes, a_leaf_shell_is_closed_over_its_rim)
{
    for (const auto& [rim, count, message] : {std::tuple{"open", 5, ""}, std::tuple{"closed", 8, ""}, std::tuple{"closed", 5, "after its point 5"}, std::tuple{"open", 1, "The leaf has 2 points"}}) {
        Nature_graph         test;
        Geometry_graph_node& hub    = test.add("formula_points", {{"rows", {"0; 1; 0"}}});
        Geometry_graph_node& points = test.add("formula_points", {{"rows", {"a = pi * i / 4", "cos(a); 1 + 0.1 * (i % 2); -sin(a)"}}, {"count", count}});
        Geometry_graph_node& shell  = test.add("leaf_shell", {{"rim", rim}, {"folds", "all"}, {"thickness", 0.02f}});
        test.connect(hub, points, "before");
        test.connect(points, shell, "points");
        test.graph.evaluate();
        if (std::string_view{message}.empty()) {
            const std::shared_ptr<erhe::geometry::Geometry> geometry = test.run(shell);
            const editor::Kit_mesh_report                   report   = editor::check_kit_mesh(geometry->get_mesh());
            EXPECT_TRUE(report.is_valid()) << rim << ": " << editor::describe_kit_mesh_problem(report);
            EXPECT_EQ(geometry->get_mesh().vertices.nb(), static_cast<GEO::index_t>(2 * (count + 1)));
        } else {
            ASSERT_EQ(shell.get_warnings().size(), 1u);
            EXPECT_NE(shell.get_warnings().front().find(message), std::string::npos) << shell.get_warnings().front();
        }
    }
}

// A box from 0 to 2 up its branch, so that w1 is half its own height, under each node that passes parts on.
TEST(Nature_nodes, parts_keep_their_wind_branch)
{
    const auto expect_wind = [](const std::vector<Wind>& winds, GEO::Mesh& mesh, const glm::vec3& root, const glm::vec3& tip, const std::size_t first, const std::size_t count, const std::string& what) {
        ASSERT_GE(winds.size(), first + count) << what;
        const glm::vec3 axis = tip - root;
        for (std::size_t v = first; v < (first + count); ++v) {
            const GEO::vec3f p = erhe::geometry::get_pointf(mesh.vertices, static_cast<GEO::index_t>(v));
            const float      w = glm::dot(glm::vec3{p.x, p.y, p.z} - root, axis) / glm::dot(axis, axis);
            EXPECT_LT(glm::distance(winds[v].origin, glm::vec4{root, w}), 1e-5f) << what << " " << v;
            EXPECT_LT(glm::distance(winds[v].axis, glm::vec4{axis, 0.25f}), 1e-5f) << what << " " << v;
            EXPECT_EQ(winds[v].leaf.z, 0.5f) << what;
        }
    };
    class Case
    {
    public:
        const char* type;
        json        parameters;
        const char* pin;
        glm::vec3   root;
        glm::vec3   tip;
    };
    for (const Case& entry : {
        Case{"transform_part", {{"translation", {1.0f, 2.0f, 3.0f}}, {"rotation", {0.0f, 0.0f, -90.0f}}, {"scale", {2.0f, 2.0f, 2.0f}}}, "in", {1.0f, 2.0f, 3.0f}, {5.0f, 2.0f, 3.0f}},
        Case{"switch_part",    {{"index", 1}}, "option 1", {0.0f, 0.0f, 0.0f}, {0.0f, 2.0f, 0.0f}},
        Case{"weld",           json::object(), "part",     {0.0f, 0.0f, 0.0f}, {0.0f, 2.0f, 0.0f}},
        Case{"repeat_part",    {{"count", 1}}, "part",     {0.0f, 0.0f, 0.0f}, {0.0f, 2.0f, 0.0f}}
    }) {
        Nature_graph         test;
        Geometry_graph_node& box    = test.add("box", c_box);
        Geometry_graph_node& branch = test.add("wind_branch", c_branch);
        Geometry_graph_node& passed = test.add(entry.type, entry.parameters);
        test.connect(box, branch, "part");
        test.connect(branch, passed, (std::string_view{entry.type} == "repeat_part") ? passed.get_input_pins()[0].get_name() : std::string_view{entry.pin});
        const std::shared_ptr<erhe::geometry::Geometry> geometry = test.run(passed);
        ASSERT_TRUE(geometry) << entry.type;
        expect_wind(get_wind(geometry->get_mesh()), geometry->get_mesh(), entry.root, entry.tip, 0, 8, entry.type);

        // As a mesh of ordinary nodes, moved there, and a part again; a part joined before it is on no branch.
        Geometry_graph_node& mesh  = test.add("part_to_geometry");
        Geometry_graph_node& moved = test.add("transform", {{"translation", {0.0f, 0.0f, 4.0f}}});
        Geometry_graph_node& part  = test.add("geometry_part");
        Geometry_graph_node& all   = test.add("part_to_geometry");
        test.connect(passed, mesh, "part");
        test.connect(mesh, moved, "in");
        test.connect(moved, part, part.get_input_pins()[0].get_name());
        test.connect(box, all, "part");
        test.connect(part, all, "part");
        test.graph.evaluate();
        ASSERT_TRUE(all.get_output(0).get_geometry()) << entry.type;
        GEO::Mesh&              joined = all.get_output(0).get_geometry()->get_mesh();
        const std::vector<Wind> winds  = get_wind(joined);
        const glm::vec3         by{0.0f, 0.0f, 4.0f};
        expect_wind(winds, joined, entry.root + by, entry.tip + by, 8, 8, std::string{entry.type} + " as a geometry");
        for (std::size_t v = 0; v < 8; ++v) {
            EXPECT_EQ(winds[v].axis, glm::vec4{0.0f}) << entry.type;
        }
    }
}

TEST(Nature_nodes, weights_and_leaf_coordinates_are_those_stated)
{
    Nature_graph         test;
    Geometry_graph_node& limb   = test.add("limb", {{"weight", "along"}});
    Geometry_graph_node& branch = test.add("wind_branch", {{"tip", {1.0f, 1.0f, 0.0f}}});
    test.connect(limb, branch, "part");
    const std::shared_ptr<erhe::geometry::Geometry> tube  = test.run(branch);
    const std::vector<Wind>                         along = get_wind(tube->get_mesh());
    const std::array<float, 3> shares = editor::get_kit_arc_shares({glm::vec3{0.0f}, glm::vec3{0.5f, 0.6f, 0.0f}, glm::vec3{1.0f, 1.0f, 0.0f}});
    ASSERT_EQ(along.size(), 17u);
    for (std::size_t v = 0; v < 15; ++v) {
        EXPECT_EQ(along[v].origin.w, shares[v / 5]) << v;
    }

    // One weight for all of it, but for those the block states.
    Geometry_graph_node& box = test.add("box", c_box);
    Geometry_graph_node& one = test.add("wind_branch", {{"weights", "one"}, {"weight", 0.75f}});
    Geometry_graph_node& leaf = test.add("leaf_coordinate", {{"attachment", {0.0f, 0.0f, 0.0f}}, {"inner", 0.5f}, {"flutter", 0.5f}});
    test.connect(box, leaf, "part");
    test.connect(leaf, one, "part");
    const std::shared_ptr<erhe::geometry::Geometry> held = test.run(one);
    for (const Wind& wind : get_wind(held->get_mesh())) {
        EXPECT_EQ(wind.origin.w, 0.75f);
        EXPECT_TRUE((wind.leaf.x == 0.0f) || (wind.leaf.x == 0.5f)) << wind.leaf.x; // the low corners and the high ones
    }

    // The end faces of a beam move as a whole, also where the block states its weights.
    Geometry_graph_node& ends = test.add("wind_branch", {{"tip", {1.0f, 1.0f, 0.0f}}, {"weights", "ends"}});
    test.connect(limb, ends, "part");
    const std::shared_ptr<erhe::geometry::Geometry> stiff = test.run(ends);
    const std::vector<Wind>                         faces = get_wind(stiff->get_mesh());
    ASSERT_EQ(faces.size(), 17u);
    for (std::size_t v = 0; v < faces.size(); ++v) {
        const GEO::vec3f p = erhe::geometry::get_pointf(stiff->get_mesh().vertices, static_cast<GEO::index_t>(v));
        EXPECT_EQ(faces[v].origin.w, ((p.x + p.y) > 1.0f) ? 1.0f : 0.0f) << v;
    }

    // By the height over the attachment along the up axis of the parts, which a transform turns.
    Geometry_graph_node& tower  = test.add("box", {{"lo", {-1.0f, 0.0f, -1.0f}}, {"hi", {5.0f, 2.0f, 1.0f}}});
    Geometry_graph_node& rising = test.add("leaf_coordinate", {{"attachment", {0.0f, 1.0f, 0.0f}}, {"flutter", 0.5f}, {"measure", "height"}});
    Geometry_graph_node& turned = test.add("transform_part", {{"rotation", {0.0f, 0.0f, 90.0f}}});
    test.connect(tower, rising, "part");
    test.connect(rising, turned, turned.get_input_pins().at(0).get_name());
    const std::shared_ptr<erhe::geometry::Geometry> lying = test.run(turned);
    const std::vector<Wind>                         waves = get_wind(lying->get_mesh());
    ASSERT_EQ(waves.size(), 8u);
    for (std::size_t v = 0; v < waves.size(); ++v) {
        const float x = erhe::geometry::get_pointf(lying->get_mesh().vertices, static_cast<GEO::index_t>(v)).x;
        EXPECT_EQ(waves[v].leaf.x, (x < -1.0f) ? 0.5f : 0.0f) << v; // up is -x now
    }

    // A geometry with leaf coordinates alone can be put on a branch.
    Geometry_graph_node& mesh  = test.add("part_to_geometry");
    Geometry_graph_node& part  = test.add("geometry_part");
    Geometry_graph_node& other = test.add("wind_branch", {{"weights", "one"}});
    test.connect(leaf, mesh, "part");
    test.connect(mesh, part, part.get_input_pins()[0].get_name());
    test.connect(part, other, "part");
    const std::shared_ptr<erhe::geometry::Geometry> again = test.run(other);
    float most = 0.0f;
    for (const Wind& wind : get_wind(again->get_mesh())) {
        EXPECT_EQ(wind.origin.w, 1.0f);
        most = std::max(most, wind.leaf.x);
    }
    EXPECT_EQ(most, 0.5f);
}

TEST(Nature_nodes, a_part_is_on_one_branch)
{
    for (const char* const type : {"wind_branch", "foliage_tier", "geometry_part"}) {
        Nature_graph         test;
        const bool           is_mesh = std::string_view{type} == "geometry_part";
        Geometry_graph_node& box     = test.add("box", c_box);
        Geometry_graph_node& inner   = is_mesh ? test.add("wind_branch") : test.add(type);
        Geometry_graph_node& outer   = test.add("wind_branch");
        if (inner.get_factory_type_name() == "wind_branch" || is_mesh) {
            test.connect(box, inner, "part");
        }
        if (is_mesh) {
            Geometry_graph_node& mesh = test.add("part_to_geometry");
            Geometry_graph_node& part = test.add("geometry_part");
            test.connect(inner, mesh, "part");
            test.connect(mesh, part, part.get_input_pins()[0].get_name());
            test.connect(part, outer, "part");
        } else {
            test.connect(inner, outer, "part");
        }
        test.graph.evaluate();
        EXPECT_EQ(outer.get_warnings(), std::vector<std::string>{"A part is on a wind branch already, and a part is on one alone"}) << type;
    }
}

TEST(Nature_nodes, values_that_make_no_piece_are_refused)
{
    class Case
    {
    public:
        const char* type;
        json        parameters;
        const char* message;
    };
    for (const Case& entry : {
        Case{"rock_piece",      json::object(),                               "The rock has no stations"},
        Case{"foliage_clump",   {{"radii", {0.0f, 1.0f, 1.0f}}},              "The clump has no size"},
        Case{"foliage_tier",    {{"radius", 0.0f}},                           "The tier has no size"},
        Case{"foliage_tier",    {{"phase", 1.0f}},                            "The phase is 1"},
        Case{"trunk",           {{"height", -1.0f}},                          "The trunk has no size"},
        Case{"limb",            {{"sides", 2}},                               "The limb has 2 sides"},
        Case{"limb",            {{"end", {0.5f, 0.6f, 0.0f}}},                "Two points of the limb are one"},
        Case{"limb",            {{"elbow", {0.0f, 0.0f, 0.5f}}},              "The limb turns out of its plane"},
        Case{"leaf",            {{"width", 0.0f}},                            "The leaf has no width"},
        Case{"leaf",            {{"base_handle", {0.0f, 0.0f, 0.0f}}},        "The leaf has no direction"},
        Case{"leaf",            {{"steps", 65}},                              "A leaf takes 1 to 64 steps"},
        Case{"leaf_shell",      json::object(),                               "The leaf has no points"}
    }) {
        Nature_graph         test;
        Geometry_graph_node& node = test.add(entry.type, entry.parameters);
        test.graph.evaluate();
        ASSERT_EQ(node.get_warnings().size(), 1u) << entry.type << " " << entry.message;
        EXPECT_NE(node.get_warnings().front().find(entry.message), std::string::npos) << node.get_warnings().front();
        EXPECT_EQ(node.get_output(0).get_part()->get_part_count(), 0u);
    }
    for (const Case& entry : {
        Case{"wind_branch",     {{"tip", {0.0f, 0.0f, 0.0f}}},                "are one point"},
        Case{"wind_branch",     {{"phase", 1.0f}},                            "The phase is 1"},
        Case{"wind_branch",     {{"flexibility", 2.0f}},                      "The flexibility is 2"},
        Case{"leaf_coordinate", {{"inner", -1.0f}},                           "The inner distance is -1"}
    }) {
        Nature_graph         test;
        Geometry_graph_node& box  = test.add("box", c_box);
        Geometry_graph_node& node = test.add(entry.type, entry.parameters);
        test.graph.evaluate();
        EXPECT_FALSE(node.get_output(0).has_value()); // without a part there is nothing to refuse
        test.connect(box, node, "part");
        node.mark_dirty(); // the graph alone does not tell a node of a link
        test.graph.evaluate();
        ASSERT_EQ(node.get_warnings().size(), 1u) << entry.type << " " << entry.message;
        EXPECT_NE(node.get_warnings().front().find(entry.message), std::string::npos) << node.get_warnings().front();
    }
    Nature_graph         test;
    Geometry_graph_node& clump = test.add("foliage_clump");
    for (const json& bad : {json{{"base", "square"}}, json{{"first_draw", -1}}, json{{"slot", 16}}, json{{"radii", 1.0f}}, json{{"stream", 1}}, json{{"frame", 1.0f}}}) {
        EXPECT_FALSE(clump.refuse_parameters(bad).empty()) << bad;
    }
    for (const auto& [rows, message] : {
        std::pair{json{{1.0f, 1.0f}},                "A rock has 1 stations"},
        std::pair{json{{1.0f, 0.5f}, {0.5f, 0.9f}},  "The last station is at 0.9"},
        std::pair{json{{1.0f, 0.99f}, {0.5f, 1.0f}}, "is less than 0.04 over 0.99"},
        std::pair{json{{0.0f, 0.5f}, {0.5f, 1.0f}},  "The station 1 has the scale 0"}
    }) {
        Geometry_graph_node& stations = test.add("profile", {{"rows", rows}});
        Geometry_graph_node& rock     = test.add("rock_piece");
        test.connect(stations, rock, "stations");
        test.graph.evaluate();
        ASSERT_EQ(rock.get_warnings().size(), 1u) << message;
        EXPECT_NE(rock.get_warnings().front().find(message), std::string::npos) << rock.get_warnings().front();
    }
}

namespace {

// Rock Shaft: a foot, three strata with a ledge after the first, a cap.
const json c_shaft_rows{{"rows", {
    "1; 0; 0", "1; 0; 0", "0.8; 0.1; 0.25", "1; 0; 0", "0.7; 0.4; 0", "1.05; 1; 1", "0.65; 0.5; 0", "1; 1; 2", "0.6; 0.7; 0", "0.95; 2; 0", "0.5; 0.85; 0", "1; 3; 0", "0.8; 0.95; 0", "1; -1; 0"
}}};
const std::array<editor::Kit_rock_shaft_row, 7> c_shaft_row_list{{
    {.t = 0.0f, .scale = 1.0f}, {.t = 0.1f, .scale = 0.8f, .cut = 0.25f},
    {.t = 0.4f, .scale = 0.7f, .band = 1.05f, .stratum = 1, .kind = editor::Kit_shaft_row_kind::lip}, {.t = 0.5f, .scale = 0.65f, .stratum = 1, .kind = editor::Kit_shaft_row_kind::shelf},
    {.t = 0.7f, .scale = 0.6f, .band = 0.95f, .stratum = 2}, {.t = 0.85f, .scale = 0.5f, .stratum = 3}, {.t = 0.95f, .scale = 0.8f, .stratum = -1}
}};

// Rock Face: a level base, two rows that move and a level top.
const json c_face_rows{{"rows", {"1; 0; 0", "0; 0; 0", "0.9; 0.5; 0.1", "0; 0; 0", "0.8; 1; 0.1", "1; 0; 0", "0.7; 1.5; 0", "1; 0; 0"}}};

void expect_bits(const std::shared_ptr<erhe::geometry::Geometry>& geometry, const Bits& bits, const std::string& what)
{
    ASSERT_TRUE(geometry) << what;
    EXPECT_EQ(editor::kit_test::get_mesh_bits(geometry->get_mesh()), bits) << what;
    const editor::Kit_mesh_report report = editor::check_kit_mesh(geometry->get_mesh());
    EXPECT_TRUE(report.is_valid()) << what << ": " << editor::describe_kit_mesh_problem(report);
}

} // anonymous namespace

TEST(Nature_nodes, a_stone_is_its_block)
{
    const std::array<editor::Kit_rock_station, 3> given{{{0.34f, 1.0f}, {0.72f, 0.82f}, {1.0f, 0.46f}}};
    for (const float tilt : {0.0f, 0.5f}) {
        Nature_graph         test;
        Geometry_graph_node& stations = test.add("profile", c_stations);
        Geometry_graph_node& frame    = test.add("frame", c_turned_frame);
        Geometry_graph_node& stone    = test.add("stone", {{"origin", {1.0f, 0.25f, 0.5f}}, {"size", 1.5f}, {"height", 0.75f}, {"turn", 0.5f}, {"crown", 0.125f}, {"tilt", tilt}, {"tilt_azimuth", 1.0f}, {"seed", 7}, {"first_draw", 3}});
        test.connect(stations, stone, "stations");
        test.connect(frame, stone, "frame");
        Kit_random random{7};
        random.skip(3);
        const Bits bits = build([&](Kit_mesh_builder& builder) {
            editor::add_kit_stone(
                builder, c_turned, random, editor::Kit_stone_form{.stations = given, .crown = 0.125f},
                editor::Kit_stone_piece{.origin = {1.0f, 0.25f, 0.5f}, .size = 1.5f, .height = 0.75f, .turn = 0.5f, .tilt = tilt, .tilt_azimuth = 1.0f}
            );
        });
        expect_bits(test.run(stone), bits, "stone");
        Kit_random next{7};
        next.skip(static_cast<uint64_t>(stone.get_output(1).get_int(-1)));
        EXPECT_EQ(next.next_u32(), random.next_u32());
    }
}

TEST(Nature_nodes, a_rock_shaft_is_its_block_and_tells_both_next_draws)
{
    for (const int columns : {3, 12, 20}) {
        Nature_graph         test;
        Geometry_graph_node& rows  = test.add("formula_points", c_shaft_rows);
        Geometry_graph_node& frame = test.add("frame", c_turned_frame);
        Geometry_graph_node& shaft = test.add("rock_shaft", {{"columns", columns}, {"lean", 0.1f}, {"apex_drift", 0.05f}, {"shelf_slot", 1}, {"top_slot", 2}, {"seed", 7}, {"first_draw", 3}, {"cell_stream", "cells"}, {"ledge_stream", "ledges"}});
        test.connect(rows, shaft, "rows");
        test.connect(frame, shaft, "frame");
        Kit_random points{7};
        Kit_random cells {7, "cells"};
        Kit_random ledges{7, "ledges"};
        points.skip(3);
        const Bits bits = build([&](Kit_mesh_builder& builder) {
            editor::add_kit_rock_shaft(builder, c_turned, editor::Kit_rock_shaft_draws{.points = points, .cells = cells, .ledges = ledges}, editor::Kit_rock_shaft{
                .rows = c_shaft_row_list, .columns = columns, .lean = 0.1f, .apex_drift = 0.05f, .shelf_slot = 1, .top_slot = 2
            });
        });
        expect_bits(test.run(shaft), bits, std::to_string(columns));
        Kit_random next     {7};
        Kit_random next_cell{7, "cells"};
        next     .skip(static_cast<uint64_t>(shaft.get_output(2).get_int(-1)));
        next_cell.skip(static_cast<uint64_t>(shaft.get_output(1).get_int(-1)));
        EXPECT_EQ(next.next_u32(), points.next_u32());
        EXPECT_EQ(next_cell.next_u32(), cells.next_u32());
    }
}

// A shaft whatever its draws, within the limits of its check.
TEST(Nature_nodes, a_rock_shaft_of_any_seed_is_a_solid)
{
    Kit_random random{1};
    for (int seed = 0; seed < 200; ++seed) {
        const editor::Kit_rock_shaft shaft{
            .rows        = c_shaft_row_list,
            .columns     = 3 + static_cast<int>(random.next_u32() % 40u),
            .lean        = random.next_range(0.0f, 0.3f),
            .roughness   = random.next_unit(),
            .ledge_depth = random.next_range(0.0f, 0.5f),
            .top_shift   = random.next_unit(),
            .apex_rise   = random.next_range(0.01f, 0.5f)
        };
        ASSERT_EQ(editor::check_kit_rock_shaft(shaft), "");
        Kit_random points{seed};
        Kit_random cells {seed, "cells"};
        Kit_random ledges{seed, "ledges"};
        Kit_mesh_builder builder;
        editor::add_kit_rock_shaft(builder, Kit_frame{}, editor::Kit_rock_shaft_draws{.points = points, .cells = cells, .ledges = ledges}, shaft);
        GEO::Mesh mesh{3, true};
        builder.write(mesh);
        const editor::Kit_mesh_report report = editor::check_kit_mesh(mesh);
        EXPECT_TRUE(report.is_valid()) << seed << ": " << editor::describe_kit_mesh_problem(report);
    }
}

TEST(Nature_nodes, a_wall_of_a_rock_face_is_its_blocks)
{
    Nature_graph         test;
    Geometry_graph_node& rows     = test.add("formula_points", c_face_rows);
    Geometry_graph_node& bulges   = test.add("formula_points", {{"rows", {"0.5; 1; 0.75", "-1; 0; 0"}}});
    Geometry_graph_node& patches  = test.add("formula_points", {{"rows", {"0.25 * i; 0; 0"}}, {"count", 6}});
    Geometry_graph_node& features = test.add("formula_points", {{"rows", {"eq(i, 2); 0; 0"}}, {"count", 6}});
    Geometry_graph_node& face     = test.add("rock_face", {{"columns", 5}, {"length", 2.5f}, {"side_jitter", 0.1f}, {"noise", 0.05f}, {"patch_width", 2}, {"rim", 0.125f}, {"least_z", 0.25f}, {"seed", 7}, {"first_draw", 3}, {"stream", "face"}});
    Geometry_graph_node& frame    = test.add("frame", c_turned_frame);
    Geometry_graph_node& solid    = test.add("grid_solid", {{"row_points", 6}, {"end", -0.5f}, {"top_slot", 1}});
    for (const auto& [node, pin] : {std::pair{&rows, "rows"}, std::pair{&bulges, "bulges"}, std::pair{&patches, "patches"}, std::pair{&features, "features"}}) {
        test.connect(*node, face, pin);
    }
    test.connect(face, solid, "points");
    test.connect(frame, solid, "frame");
    const std::array<editor::Kit_rock_face_row, 4> row_list{{{.y = 0.0f, .z = 1.0f}, {.y = 0.5f, .z = 0.9f, .jitter = 0.1f}, {.y = 1.0f, .z = 0.8f, .jitter = 0.1f, .patch_row = 1}, {.y = 1.5f, .z = 0.7f, .patch_row = 1}}};
    const std::array<editor::Kit_rock_bulge, 1>    bulge_list{{{.x = 0.5f, .y = 1.0f, .radius = 0.75f, .amount = -1.0f}}};
    const std::array<float, 6>                     patch_list{0.0f, 0.25f, 0.5f, 0.75f, 1.0f, 1.25f};
    const std::array<float, 6>                     feature_list{0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f};
    Kit_random             random{7, "face"};
    std::vector<glm::vec3> points;
    random.skip(3);
    editor::make_kit_rock_face(random, editor::Kit_rock_face{
        .rows = row_list, .columns = 5, .length = 2.5f, .side_jitter = 0.1f, .noise = 0.05f, .bulges = bulge_list, .patches = patch_list, .patch_width = 2, .features = feature_list,
        .rim = 0.125f, .least_z = 0.25f
    }, points);
    const Bits bits = build([&points](Kit_mesh_builder& builder) {
        editor::add_kit_grid_solid(builder, c_turned, editor::Kit_grid_solid{.points = points, .row_points = 6, .end = -0.5f, .top_slot = 1});
    });
    expect_bits(test.run(solid), bits, "wall");
    EXPECT_EQ(face.get_output(0).get_points()->positions, points);
    Kit_random next{7, "face"};
    next.skip(static_cast<uint64_t>(face.get_output(1).get_int(-1)));
    EXPECT_EQ(next.next_u32(), random.next_u32());
}

TEST(Nature_nodes, ground_is_a_solid_under_its_grid)
{
    Nature_graph         test;
    Geometry_graph_node& points = test.add("formula_points", {{"rows", {"i; 1 + 0.25 * sin(i + 2 * j); j / 2"}}, {"count", 5}, {"around", 4}});
    Geometry_graph_node& frame  = test.add("frame", c_turned_frame);
    Geometry_graph_node& solid  = test.add("grid_solid", {{"side", "ground"}, {"row_points", 4}, {"end", 0.25f}, {"slot", 2}});
    test.connect(points, solid, "points");
    test.connect(frame, solid, "frame");
    const std::shared_ptr<erhe::geometry::Geometry> geometry = test.run(solid);
    ASSERT_TRUE(geometry);
    EXPECT_EQ(geometry->get_mesh().vertices.nb(), 24u); // the grid and four corners
    const editor::Kit_mesh_report report = editor::check_kit_mesh(geometry->get_mesh());
    EXPECT_TRUE(report.is_valid()) << editor::describe_kit_mesh_problem(report);
}

TEST(Nature_nodes, lists_of_points_are_measured_laid_out_and_levelled)
{
    Nature_graph         test;
    Geometry_graph_node& rings   = test.add("formula_points", {{"rows", {"select(eq(j, 1), 3, 0); i * (1 + eq(j, 1)); select(eq(j, 2), 4, 0)"}}, {"count", 3}, {"around", 3}});
    Geometry_graph_node& closed  = test.add("loft_lengths", {{"ring_points", 3}});
    Geometry_graph_node& open    = test.add("loft_lengths", {{"ring_points", 3}, {"wrap", "open"}});
    Geometry_graph_node& lattice = test.add("hex_lattice", {{"radius", 1.5f}, {"spacing", 1.0f}});
    Geometry_graph_node& few     = test.add("hex_lattice", {{"radius", 1.5f}, {"spacing", 0.1f}, {"most", 10}});
    Geometry_graph_node& heights = test.add("formula_points", {{"rows", {"p.x; select(eq(i, 3), 0, 9); p.y"}}});
    Geometry_graph_node& level   = test.add("limit_rise", {{"reach", 1.1f}, {"rise", 2.0f}});
    test.connect(rings, closed, "points");
    test.connect(rings, open, "points");
    test.connect(lattice, heights, "over");
    test.connect(heights, level, "points");
    test.graph.evaluate();
    EXPECT_FLOAT_EQ(closed.get_output(0).get_float(), 4.0f); // two steps of 2 m along the second line
    EXPECT_FLOAT_EQ(open.get_output(0).get_float(), 4.0f);
    EXPECT_FLOAT_EQ(closed.get_output(1).get_float(), 4.0f + std::sqrt(9.0f + 4.0f) + std::sqrt(25.0f + 4.0f));
    EXPECT_FLOAT_EQ(open.get_output(1).get_float(), std::sqrt(9.0f + 4.0f) + std::sqrt(25.0f + 4.0f));

    // A pyramid of 45 degrees on a steeper foot.
    Geometry_graph_node& steps = test.add("formula_points", {{"rows", {"r = select(eq(i, 0), 1.1, 1)", "a = pi / 2 * j", "r * cos(a); i; -r * sin(a)"}}, {"count", 2}, {"around", 4}});
    Geometry_graph_node& whole = test.add("loft_slope", {{"last_point", {0.0f, 1.0f + std::sqrt(0.5f), 0.0f}}});
    Geometry_graph_node& roof  = test.add("loft_slope", {{"last_point", {0.0f, 1.0f + std::sqrt(0.5f), 0.0f}}, {"first_ring", 1}});
    Geometry_graph_node& foot  = test.add("loft_slope", {{"last_end", "open"}});
    Geometry_graph_node& flat  = test.add("loft_slope", {{"last_end", "open"}, {"first_ring", 1}});
    for (Geometry_graph_node* const slope : {&whole, &roof, &foot, &flat}) {
        test.connect(steps, *slope, "points");
    }
    test.graph.evaluate();
    const float steep = glm::degrees(std::atan(1.0f / (0.1f * std::sqrt(0.5f))));
    EXPECT_NEAR(whole.get_output(0).get_float(), steep, 1.0e-3f);
    EXPECT_NEAR(foot.get_output(0).get_float(), steep, 1.0e-3f);
    EXPECT_NEAR(roof.get_output(0).get_float(), 45.0f, 1.0e-3f);
    EXPECT_EQ(flat.get_output(0).get_float(), 0.0f); // no facet

    // The middle and the six about it.
    EXPECT_EQ(lattice.get_output(1).get_int(), 7);
    EXPECT_EQ(lattice.get_output(2).get_float(), 1.0f);
    ASSERT_EQ(lattice.get_output(0).get_profile()->points.size(), 7u);
    EXPECT_EQ(lattice.get_output(0).get_profile()->points[3], glm::vec2(0.0f));
    EXPECT_LE(few.get_output(1).get_int(), 10);
    EXPECT_GT(few.get_output(2).get_float(), 0.1f);
    for (std::size_t i = 0; i < 7; ++i) {
        EXPECT_EQ(level.get_output(0).get_points()->positions[i].y, (i == 3) ? 0.0f : 2.0f) << i;
    }
    EXPECT_EQ(heights.get_output(0).get_points()->positions[0].y, 9.0f); // the list on the other pin stays
}

TEST(Nature_nodes, values_that_make_no_rock_or_list_are_refused)
{
    class Case
    {
    public:
        const char* type;
        json        parameters;
        const char* pin;  // of the list; null: none
        json        list; // the rows of formula_points
        const char* message;
    };
    const json stations = c_stations["rows"];
    const json shaft    = c_shaft_rows["rows"];
    const json face     = c_face_rows["rows"];
    const auto change   = [](json rows, const std::size_t index, const char* const text) { rows[index] = text; return rows; };
    const json grid{"-1; 0; j", "0; 0; j", "1; 0; j"};
    for (const Case& entry : {
        Case{"stone",        json::object(),                             nullptr,  {}, "The stone has no stations"},
        Case{"rock_shaft",   json::object(),                             nullptr,  {}, "There are no rows"},
        Case{"rock_shaft",   {{"columns", 2}},                           "rows",   shaft, "The columns are 2"},
        Case{"rock_shaft",   {{"columns", 1000000000}},                  "rows",   shaft, "The columns are 1000000000"},
        Case{"rock_shaft",   {{"height", 0.0f}},                         "rows",   shaft, "no size"},
        Case{"rock_shaft",   {{"roughness", 1.5f}},                      "rows",   shaft, "The roughness is 1.5"},
        Case{"rock_shaft",   {{"ledge_depth", 0.75f}},                   "rows",   shaft, "The ledge depth is 0.75"},
        Case{"rock_shaft",   {{"least_ledge", 170.0f}},                  "rows",   shaft, "from 170 to 150 degrees"},
        Case{"rock_shaft",   {{"top_slot", 16}},                         "rows",   shaft, "The slots are 0 and 16"},
        Case{"rock_shaft",   json::object(),                             "rows",   {"1; 0; 0"}, "1 points are no rows"},
        Case{"rock_shaft",   json::object(),                             "rows",   {"1; 0; 0", "1; 0; 0"}, "0 strata"},
        Case{"rock_shaft",   json::object(),                             "rows",   change(shaft, 2, "0.8; 0; 0"), "The row 2 is at 0 of the height"},
        Case{"rock_shaft",   json::object(),                             "rows",   change(shaft, 3, "1; 2; 0"), "The row 2 is of the stratum 2"},
        Case{"rock_shaft",   json::object(),                             "rows",   change(shaft, 5, "1; 1; 0"), "The row 4: a lip row"},
        Case{"rock_shaft",   json::object(),                             "rows",   change(shaft, 5, "1; 1; 3"), "of the kind 3"},
        Case{"rock_shaft",   json::object(),                             "rows",   change(shaft, 5, "1; 1; 0.5"), "of the kind 0.5"},
        Case{"rock_face",    json::object(),                             nullptr,  {}, "There are no rows"},
        Case{"rock_face",    {{"columns", 1}},                           "rows",   face, "1 columns"},
        Case{"rock_face",    {{"columns", 2000000000}},                  "rows",   face, "2000000000 columns"},
        Case{"rock_face",    {{"side_jitter", 0.25f}},                   "rows",   face, "The side jitter is 0.25"},
        Case{"rock_face",    {{"patch_width", 0}},                       "rows",   face, "0 columns wide"},
        Case{"rock_face",    json::object(),                             "rows",   change(face, 4, "0.8; 0.6; 0.1"), "can meet the one below"},
        Case{"grid_solid",   json::object(),                             nullptr,  {}, "The solid has no points"},
        Case{"grid_solid",   {{"row_points", 0}},                        "points", grid, "make no grid"},
        Case{"grid_solid",   {{"side", "ground"}, {"row_points", 1}},    "points", grid, "make no grid"},
        Case{"grid_solid",   {{"side", "ground"}, {"row_points", 3}},    "points", grid, "make no grid"},
        Case{"grid_solid",   {{"row_points", 3}, {"end", -5.0f}},        "points", {"0; 0; 1", "1; 0; 1", "1; 0; 2", "0; 1; 1", "1; 1; 1", "2; 1; 1"}, "turns back at the point 2 of the row 1"},
        Case{"grid_solid",   {{"row_points", 2}, {"end", 5.0f}},         "points", {"0; 0; 1", "1; 0; 1", "0; 1; 1", "1; 1; 1"}, "past the end"},
        Case{"grid_solid",   {{"row_points", 2}, {"end", 0.0f}},         "points", {"0; 0; 1", "1; 0; 1", "0; 1; 1", "1; 2; 1"}, "The last row of a wall is not level"},
        Case{"grid_solid",   {{"row_points", 2}, {"end", 0.0f}},         "points", {"0; 0; 1", "1; 0; 1", "0; 1; 1", "1; 1; 1", "0; 1.1; 5", "1; 1.1; 5"}, "hides a part of itself"},
        Case{"loft_lengths", json::object(),                             nullptr,  {}, "there is no list"},
        Case{"loft_lengths", {{"ring_points", 0}},                       "points", {"0; 0; 0"}, "no rings of 0"},
        Case{"loft_slope",   json::object(),                             nullptr,  {}, "there is no list"},
        Case{"loft_slope",   {{"ring_points", 2}},                       "points", {"0; 0; 0", "1; 0; 0"}, "no rings of 2"},
        Case{"loft_slope",   {{"ring_points", 3}, {"first_ring", 1}},    "points", {"0; 0; 0", "1; 0; 0", "0; 0; 1"}, "The first ring is 1 of 1"},
        Case{"loft_slope",   {{"ring_points", 3}, {"first_ring", -1}},   "points", {"0; 0; 0", "1; 0; 0", "0; 0; 1"}, "The first ring is -1 of 1"},
        Case{"hex_lattice",  {{"spacing", 0.0f}},                        nullptr,  {}, "the spacing 0"},
        Case{"hex_lattice",  {{"spacing", 0.0001f}},                     nullptr,  {}, "up to 256 cells"},
        Case{"hex_lattice",  {{"most", 257}},                            nullptr,  {}, "The most cells are 257"},
        Case{"limit_rise",   json::object(),                             nullptr,  {}, "there is no list"},
        Case{"limit_rise",   {{"rise", -1.0f}},                          "points", {"0; 0; 0"}, "0 or more"}
    }) {
        Nature_graph         test;
        Geometry_graph_node& node = test.add(entry.type, entry.parameters);
        if (entry.pin != nullptr) {
            test.connect(test.add("formula_points", {{"rows", entry.list}}), node, entry.pin);
        }
        test.graph.evaluate();
        const std::string what = std::string{entry.type} + ": " + entry.message;
        ASSERT_EQ(node.get_warnings().size(), 1u) << what;
        EXPECT_NE(node.get_warnings().front().find(entry.message), std::string::npos) << what << ", not " << node.get_warnings().front();
        const std::shared_ptr<const editor::Kit_part_list> part = node.get_output(0).get_part();
        EXPECT_TRUE(part ? (part->get_part_count() == 0) : !node.get_output(0).has_value()) << what;
        EXPECT_EQ(node.get_evaluation_problem().empty(), static_cast<bool>(part)) << what; // it refuses a level kit shape either way
    }
    for (const auto& [parameters, message] : {
        std::pair{json{{"depth", 3.0f}},                               "The depth is 3"},
        std::pair{json{{"least_chamfer", 0.3f}},                       "The chamfers are from 0.3 to 0.2"},
        std::pair{json{{"variation", 2.0f}},                           "the variation 2"},
        std::pair{json{{"least_sides", 3}},                            "A rock takes 4 to 64 sides"},
        std::pair{json{{"side_choices", 1000000000}},                  "A rock takes 4 to 64 sides"},
        std::pair{json{{"height", 0.0f}},                              "The stone has no size"}
    }) {
        Nature_graph         test;
        Geometry_graph_node& profile = test.add("profile", {{"rows", stations}});
        Geometry_graph_node& stone   = test.add("stone", parameters);
        test.connect(profile, stone, "stations");
        test.graph.evaluate();
        ASSERT_EQ(stone.get_warnings().size(), 1u) << message;
        EXPECT_NE(stone.get_warnings().front().find(message), std::string::npos) << stone.get_warnings().front();
    }
}
