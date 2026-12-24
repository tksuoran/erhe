#include "geometry_graph/test/group_instance.hpp"

#include "geometry_graph/geometry_graph.hpp"
#include "geometry_graph/geometry_graph_node.hpp"
#include "geometry_graph/geometry_graph_node_factory.hpp"
#include "level/kit_blocks.hpp"
#include "level/kit_foliage.hpp"
#include "level/kit_geometry.hpp"
#include "level/kit_leaf.hpp"
#include "level/kit_mesh_builder.hpp"
#include "level/kit_part_list.hpp"
#include "level/kit_rock.hpp"
#include "level/kit_shape_checks.hpp"
#include "level/test/kit_mesh_bits.hpp"

#include "erhe_geometry/geometry.hpp"
#include "erhe_graph/link.hpp"
#include "erhe_graph/pin.hpp"

#include <geogram/mesh/mesh.h>
#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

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
