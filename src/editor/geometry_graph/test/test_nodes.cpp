#include "geometry_graph/test/group_instance.hpp"
#include "level/kit_profile.hpp"

#include "geometry_graph/geometry_graph_node.hpp"
#include "geometry_graph/geometry_graph_node_factory.hpp"
#include "geometry_graph/nodes/compare_node.hpp"
#include "geometry_graph/nodes/expression_node.hpp"
#include "geometry_graph/nodes/frame_node.hpp"
#include "geometry_graph/nodes/group_nodes.hpp"
#include "geometry_graph/nodes/instance_nodes.hpp"
#include "geometry_graph/nodes/math_node.hpp"
#include "geometry_graph/nodes/switch_node.hpp"
#include "geometry_graph/nodes/value_nodes.hpp"
#include "level/kit_frame.hpp"
#include "level/kit_random.hpp"

#include "erhe_geometry/geometry.hpp"
#include "erhe_graph/link.hpp"
#include "erhe_graph/pin.hpp"

#include <fmt/format.h>
#include <geogram/mesh/mesh.h>
#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <set>

namespace {

using editor::Geometry_graph;
using editor::Geometry_graph_node;
using editor::Math_node;

// A graph of factory made nodes.
class Test_graph
{
public:
    ~Test_graph() noexcept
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

    void connect(Geometry_graph_node& source, Geometry_graph_node& sink, const std::size_t slot, const std::size_t source_slot = 0)
    {
        ASSERT_NE(graph.connect(&source.get_output_pins().at(source_slot), &sink.get_input_pins().at(slot)), nullptr);
    }

    Geometry_graph graph;

private:
    std::vector<std::shared_ptr<Geometry_graph_node>> m_nodes;
};

} // anonymous namespace

TEST(Geometry_graph_nodes, value_nodes_output_their_value)
{
    Test_graph           test;
    Geometry_graph_node& number = test.add("float",   {{"value", 2.5f}});
    Geometry_graph_node& count  = test.add("integer", {{"value", 7}});
    Geometry_graph_node& vector = test.add("vector",  {{"value", {1.0f, 2.0f, 3.0f}}});
    test.graph.evaluate();
    EXPECT_EQ(number.get_output(0).get_float(), 2.5f);
    EXPECT_EQ(count .get_output(0).get_int(),   7);
    EXPECT_EQ(vector.get_output(0).get_vec3(),  (glm::vec3{1.0f, 2.0f, 3.0f}));
}

TEST(Geometry_graph_nodes, an_integer_and_a_vector_take_linked_floats)
{
    Test_graph           test;
    Geometry_graph_node& number = test.add("float");
    Geometry_graph_node& count  = test.add("integer", {{"value", 7}});
    Geometry_graph_node& vector = test.add("vector",  {{"value", {1.0f, 2.0f, 3.0f}}});
    test.connect(number, count,  0);
    test.connect(number, vector, 1);
    for (const auto& [value, expected] : std::initializer_list<std::pair<float, int>>{{2.4f, 2}, {2.5f, 3}, {-2.5f, -3}, {-2147483648.0f, std::numeric_limits<int>::min()}}) {
        number.read_parameters({{"value", value}});
        test.graph.evaluate();
        EXPECT_EQ(count.get_output(0).get_int(), expected) << value;
        EXPECT_TRUE(count.get_warnings().empty());
        EXPECT_EQ(vector.get_output(0).get_vec3(), (glm::vec3{1.0f, value, 3.0f}));
    }
    for (const float value : {2147483648.0f, std::numeric_limits<float>::infinity(), std::numeric_limits<float>::quiet_NaN()}) {
        static_cast<editor::Float_value_node&>(number).set_value(editor::Float_value_node::value_property, value);
        test.graph.evaluate();
        EXPECT_EQ(count.get_output(0).get_int(), 7) << value;
        EXPECT_EQ(count.get_warnings().size(), 1u);
    }
}

TEST(Geometry_graph_nodes, math_operations)
{
    class Case
    {
    public:
        Math_node::Math_operation operation;
        float                     expected;
    };
    constexpr float a = 9.0f;
    constexpr float b = 2.0f;
    const Case cases[] = {
        {Math_node::Math_operation::add,         11.0f},
        {Math_node::Math_operation::subtract,     7.0f},
        {Math_node::Math_operation::multiply,    18.0f},
        {Math_node::Math_operation::divide,       4.5f},
        {Math_node::Math_operation::power,       81.0f},
        {Math_node::Math_operation::minimum,      2.0f},
        {Math_node::Math_operation::maximum,      9.0f},
        {Math_node::Math_operation::absolute,     9.0f},
        {Math_node::Math_operation::square_root,  3.0f},
        {Math_node::Math_operation::sine,         std::sin(a)},
        {Math_node::Math_operation::cosine,       std::cos(a)},
    };
    for (const Case& entry : cases) {
        Test_graph           test;
        Geometry_graph_node& a_node = test.add("float", {{"value", a}});
        Geometry_graph_node& math   = test.add("math",  {{"operation", static_cast<int>(entry.operation)}, {"b", b}}); // b is not linked
        test.connect(a_node, math, 0);
        test.graph.evaluate();
        EXPECT_FLOAT_EQ(math.get_output(0).get_float(), entry.expected) << "operation " << static_cast<int>(entry.operation);
    }
}

TEST(Geometry_graph_nodes, box_takes_its_size_from_links_and_parameters)
{
    Test_graph           test;
    Geometry_graph_node& width = test.add("float",    {{"value", 4.0f}});
    Geometry_graph_node& box   = test.add("mesh_box", {{"size", {1.0f, 2.0f, 3.0f}}, {"subdivisions", {0, 0, 0}}});
    test.connect(width, box, 0);
    test.graph.evaluate();
    const std::shared_ptr<erhe::geometry::Geometry> geometry = box.get_output(0).get_geometry();
    ASSERT_TRUE(geometry);
    const editor::test::Mesh_content content = editor::test::get_mesh_content(*geometry);
    EXPECT_EQ(content.facet_sizes.size(), 6u);
    glm::vec3 min_corner{1000.0f};
    glm::vec3 max_corner{-1000.0f};
    for (std::size_t i = 0; i < content.positions.size(); i += 3) {
        const glm::vec3 position{content.positions[i], content.positions[i + 1], content.positions[i + 2]};
        min_corner = glm::min(min_corner, position);
        max_corner = glm::max(max_corner, position);
    }
    EXPECT_EQ(max_corner - min_corner, (glm::vec3{4.0f, 2.0f, 3.0f}));
    EXPECT_TRUE(geometry->has_edge_connectivity());
}

TEST(Geometry_graph_nodes, join_merges_every_link)
{
    Test_graph           test;
    Geometry_graph_node& box    = test.add("mesh_box");
    Geometry_graph_node& sphere = test.add("mesh_sphere");
    Geometry_graph_node& cone   = test.add("mesh_cone");
    Geometry_graph_node& join   = test.add("join");
    test.connect(box,    join, 0);
    test.connect(sphere, join, 0);
    test.connect(cone,   join, 0);
    test.graph.evaluate();
    GEO::index_t vertex_count = 0;
    GEO::index_t facet_count  = 0;
    for (const Geometry_graph_node* const node : {&box, &sphere, &cone}) {
        vertex_count += node->get_output(0).get_geometry()->get_mesh().vertices.nb();
        facet_count  += node->get_output(0).get_geometry()->get_mesh().facets.nb();
    }
    const std::shared_ptr<erhe::geometry::Geometry> joined = join.get_output(0).get_geometry();
    ASSERT_TRUE(joined);
    EXPECT_EQ(joined->get_mesh().vertices.nb(), vertex_count);
    EXPECT_EQ(joined->get_mesh().facets.nb(),   facet_count);
    EXPECT_TRUE(joined->has_edge_connectivity());
}

// A payload is shared: a join that got one geometry over several links hands on the upstream one and must not process it.
TEST(Geometry_graph_nodes, join_does_not_write_an_upstream_geometry)
{
    Test_graph           test;
    Geometry_graph_node& box   = test.add("mesh_box");
    Geometry_graph_node& empty = test.add("passthrough"); // nothing linked: an empty payload
    Geometry_graph_node& join  = test.add("join");
    test.connect(box,   join, 0);
    test.connect(empty, join, 0);
    test.graph.evaluate();
    const std::shared_ptr<erhe::geometry::Geometry> geometry = box.get_output(0).get_geometry();
    ASSERT_EQ(join.get_output(0).get_geometry(), geometry);

    // build_edges() clears the edges, which resets this attribute.
    GEO::Attribute<int> mark{geometry->get_mesh().edges.attributes(), "test_mark"};
    mark.fill(7);
    join.mark_dirty();
    test.graph.evaluate();
    ASSERT_EQ(join.get_output(0).get_geometry(), geometry);
    EXPECT_EQ(mark[0], 7);
}

TEST(Geometry_graph_nodes, math_rounding)
{
    class Case
    {
    public:
        Math_node::Math_operation operation;
        float                     a;
        float                     expected;
    };
    const Case cases[] = {
        {Math_node::Math_operation::floor,  2.75f,  2.0f},
        {Math_node::Math_operation::floor, -2.25f, -3.0f},
        {Math_node::Math_operation::ceil,   2.25f,  3.0f},
        {Math_node::Math_operation::ceil,  -2.75f, -2.0f},
        {Math_node::Math_operation::round,  2.25f,  2.0f},
        {Math_node::Math_operation::round,  2.5f,   3.0f}, // .5 away from zero
        {Math_node::Math_operation::round, -2.5f,  -3.0f},
    };
    for (const Case& entry : cases) {
        Test_graph           test;
        Geometry_graph_node& math = test.add("math", {{"operation", static_cast<int>(entry.operation)}, {"a", entry.a}});
        test.graph.evaluate();
        EXPECT_EQ(math.get_output(0).get_float(), entry.expected) << "operation " << static_cast<int>(entry.operation) << " of " << entry.a;
    }
}

// The saved form of an operation is its index.
TEST(Geometry_graph_nodes, saved_operation_indices)
{
    EXPECT_EQ(static_cast<int>(Math_node::Math_operation::cosine), 10);
    EXPECT_EQ(static_cast<int>(Math_node::Math_operation::floor),  11);
    EXPECT_EQ(static_cast<int>(Math_node::Math_operation::ceil),   12);
    EXPECT_EQ(static_cast<int>(Math_node::Math_operation::round),  13);
    EXPECT_EQ(static_cast<int>(editor::Compare_node::Compare_operation::less),      0);
    EXPECT_EQ(static_cast<int>(editor::Compare_node::Compare_operation::not_equal), 5);
    EXPECT_EQ(static_cast<int>(editor::Frame_node::Frame_form::identity), 0);
    EXPECT_EQ(static_cast<int>(editor::Frame_node::Frame_form::along),    5);
}

TEST(Geometry_graph_nodes, bool_node_outputs_its_value)
{
    Test_graph           test;
    Geometry_graph_node& on  = test.add("bool", {{"value", true}});
    Geometry_graph_node& off = test.add("bool");
    test.graph.evaluate();
    EXPECT_EQ(on .get_output(0), editor::Geometry_payload{.value = true});
    EXPECT_EQ(off.get_output(0), editor::Geometry_payload{.value = false});
}

TEST(Geometry_graph_nodes, compare_operations)
{
    using Operation = editor::Compare_node::Compare_operation;
    class Case
    {
    public:
        Operation operation;
        bool      below; // 1 with 2
        bool      same;  // 2 with 2
        bool      above; // 3 with 2
    };
    const Case cases[] = {
        {Operation::less,             true,  false, false},
        {Operation::less_or_equal,    true,  true,  false},
        {Operation::greater,          false, false, true },
        {Operation::greater_or_equal, false, true,  true },
        {Operation::equal,            false, true,  false},
        {Operation::not_equal,        true,  false, true },
    };
    for (const Case& entry : cases) {
        const bool  expected[] = {entry.below, entry.same, entry.above};
        const float values[]   = {1.0f, 2.0f, 3.0f};
        for (std::size_t i = 0; i < 3; ++i) {
            Test_graph           test;
            Geometry_graph_node& a       = test.add("float",   {{"value", values[i]}});
            Geometry_graph_node& linked  = test.add("compare", {{"operation", static_cast<int>(entry.operation)}, {"a", 100.0f}, {"b", 2.0f}});
            Geometry_graph_node& typed   = test.add("compare", {{"operation", static_cast<int>(entry.operation)}, {"a", values[i]}, {"b", 2.0f}});
            test.connect(a, linked, 0);
            test.graph.evaluate();
            EXPECT_EQ(linked.get_output(0), editor::Geometry_payload{.value = expected[i]}) << static_cast<int>(entry.operation) << ", " << values[i];
            EXPECT_EQ(typed .get_output(0), editor::Geometry_payload{.value = expected[i]}) << static_cast<int>(entry.operation) << ", " << values[i];
        }
    }
    Test_graph           test;
    Geometry_graph_node& unknown = test.add("compare", {{"operation", 99}});
    test.graph.evaluate();
    EXPECT_FALSE(unknown.get_output(0).get_bool(true));
}

TEST(Geometry_graph_nodes, switch_clamps_to_the_last_linked_option)
{
    Test_graph           test;
    Geometry_graph_node& index  = test.add("integer");
    Geometry_graph_node& ten    = test.add("float", {{"value", 10.0f}});
    Geometry_graph_node& thirty = test.add("float", {{"value", 30.0f}});
    Geometry_graph_node& select = test.add("switch_float", {{"index", 2}});
    test.connect(ten,    select, 1);
    test.connect(thirty, select, 3); // option 1 is not linked
    test.graph.evaluate();
    EXPECT_EQ(select.get_output(0).get_float(), 30.0f); // by the parameter
    test.connect(index, select, 0);
    select.mark_dirty();
    const std::pair<int, float> cases[] = {{-1, 10.0f}, {0, 10.0f}, {1, 0.0f}, {2, 30.0f}, {3, 30.0f}, {5, 30.0f}, {100, 30.0f}};
    for (const auto& [value, expected] : cases) {
        index.read_parameters({{"value", value}});
        test.graph.evaluate();
        EXPECT_EQ(select.get_output(0), editor::Geometry_payload{.value = expected}) << "index " << value;
    }
}

TEST(Geometry_graph_nodes, switch_types)
{
    Test_graph           test;
    Geometry_graph_node& number   = test.add("integer",  {{"value", 7}});
    Geometry_graph_node& vector   = test.add("vector",   {{"value", {1.0f, 2.0f, 3.0f}}});
    Geometry_graph_node& box      = test.add("mesh_box");
    Geometry_graph_node& sphere   = test.add("mesh_sphere");
    Geometry_graph_node& numbers  = test.add("switch_int",      {{"index", 5}});
    Geometry_graph_node& vectors  = test.add("switch_vec3",     {{"index", 1}});
    Geometry_graph_node& meshes   = test.add("switch_geometry", {{"index", 1}});
    Geometry_graph_node& no_float = test.add("switch_float",    {{"index", 3}});
    Geometry_graph_node& no_mesh  = test.add("switch_geometry");
    test.connect(number, numbers, 6);
    test.connect(vector, vectors, 2);
    test.connect(box,    meshes,  1);
    test.connect(sphere, meshes,  2);
    test.graph.evaluate();
    EXPECT_EQ(numbers .get_output(0), editor::Geometry_payload{.value = 7});
    EXPECT_EQ(vectors .get_output(0), (editor::Geometry_payload{.value = glm::vec3{1.0f, 2.0f, 3.0f}}));
    EXPECT_EQ(meshes  .get_output(0).get_geometry(), sphere.get_output(0).get_geometry()); // shared, not copied
    EXPECT_EQ(no_float.get_output(0), editor::Geometry_payload{.value = 0.0f});
    EXPECT_FALSE(no_mesh.get_output(0).has_value());
    for (const editor::Switch_node::Type_info& info : editor::Switch_node::c_type_infos) {
        EXPECT_TRUE(editor::is_geometry_graph_node_type(info.type_name));
    }
}

TEST(Geometry_graph_nodes, random_is_the_kit_stream_at_the_index)
{
    editor::Kit_random stream{42, "lean"};
    for (int i = 0; i < 20; ++i) {
        const float          expected = stream.next_range(-2.0f, 6.0f);
        Test_graph           test;
        Geometry_graph_node& index    = test.add("integer", {{"value", i}});
        Geometry_graph_node& linked   = test.add("random",  {{"seed", 42}, {"stream", "lean"}, {"index", 99}, {"minimum", -2.0f}, {"maximum", 6.0f}});
        Geometry_graph_node& typed    = test.add("random",  {{"seed", 42}, {"stream", "lean"}, {"index", i},  {"minimum", -2.0f}, {"maximum", 6.0f}});
        test.connect(index, linked, 1);
        test.graph.evaluate();
        EXPECT_EQ(linked.get_output(0).get_float(), expected) << i;
        EXPECT_EQ(typed .get_output(0).get_float(), expected) << i;
    }
    editor::Kit_random unnamed{42};
    for (int i = 0; i < 20; ++i) {
        Test_graph           test;
        Geometry_graph_node& draw = test.add("random", {{"seed", 42}, {"stream", ""}, {"index", i}, {"minimum", -1.0f}, {"maximum", 1.0f}});
        test.graph.evaluate();
        EXPECT_EQ(draw.get_output(0).get_float(), unnamed.next_range(-1.0f, 1.0f)) << i;
    }
    Test_graph           test;
    Geometry_graph_node& first       = test.add("random", {{"seed", 42}, {"stream", "lean"}});
    Geometry_graph_node& negative    = test.add("random", {{"seed", 42}, {"stream", "lean"}, {"index", -5}});
    Geometry_graph_node& other_name  = test.add("random", {{"seed", 42}, {"stream", "turn"}});
    Geometry_graph_node& other_seed  = test.add("random", {{"seed", 43}, {"stream", "lean"}});
    test.graph.evaluate();
    EXPECT_EQ(negative  .get_output(0), first.get_output(0));
    EXPECT_NE(other_name.get_output(0), first.get_output(0));
    EXPECT_NE(other_seed.get_output(0), first.get_output(0));
}

TEST(Geometry_graph_nodes, the_draws_of_rows_are_those_of_a_random_node)
{
    const nlohmann::json inputs{{{"name", "seed"}, {"type", "int"}, {"value", 42}}, {{"name", "first"}, {"type", "int"}, {"value", 3}}};
    Test_graph           test;
    Geometry_graph_node& profile = test.add("formula_profile", {{"inputs", inputs}, {"count", 6}, {"rows", {
        "most = max(most, draw(seed, first + 2 * i))", "draw(seed, first + 2 * i); draw(seed, first + 2 * i + 1)", "if eq(i, n - 1): most; 0"
    }}});
    Geometry_graph_node& points  = test.add("formula_points",  {{"inputs", inputs}, {"count", 6}, {"around", 2}, {"rows", {"draw(seed, first + 2 * i + j); 0; 0"}}});
    Geometry_graph_node& row     = test.add("formulas",        {{"inputs", inputs}, {"rows", {"x = draw(seed, first)"}}});
    std::vector<Geometry_graph_node*> draws;
    for (int k = 0; k < 12; ++k) {
        draws.push_back(&test.add("random", {{"seed", 42}, {"stream", ""}, {"index", 3 + k}, {"minimum", 0.0f}, {"maximum", 1.0f}}));
    }
    test.graph.evaluate();
    const std::vector<glm::vec2>& pairs = profile.get_output(0).get_profile()->points;
    ASSERT_EQ(pairs.size(), 7u);
    float most = 0.0f;
    for (std::size_t k = 0; k < 12; ++k) {
        const float expected = draws[k]->get_output(0).get_float();
        EXPECT_EQ(pairs[k / 2][static_cast<glm::length_t>(k % 2)],    expected) << k;
        EXPECT_EQ(points.get_output(0).get_points()->positions[k].x, expected) << k;
        most = std::max(most, ((k % 2) == 0) ? expected : 0.0f);
    }
    EXPECT_EQ(pairs.back().x, most);
    EXPECT_EQ(row.get_output(0).get_float(), draws[0]->get_output(0).get_float());
}

TEST(Geometry_graph_nodes, a_draw_that_is_none_gives_no_output_and_says_why)
{
    for (const auto& [type, rows, cause] : std::initializer_list<std::tuple<const char*, nlohmann::json, const char*>>{
        {"formula_points",  {"draw(1, i - 1); 0; 0"},                    "the row 1 is nan: draw(1, -1): a draw takes"},
        {"formula_profile", {"bool low = lt(draw(1, i - 1), 0.5)", "low; 0"}, "the row 'low' is nan: draw(1, -1): a draw takes"},
        {"formula_profile", {"if lt(draw(i + 0.5, 0), 2): 0; 0"},        "the condition of the row 1 is nan: draw(0.5, 0): a draw takes"},
        {"formulas",        {"k = 0 - 1", "bool low = gt(draw(1, k), 0.5)"}, "the row 'low' is nan: draw(1, -1): a draw takes"}
    }) {
        Test_graph           test;
        Geometry_graph_node& node = test.add(type, {{"rows", rows}});
        test.graph.evaluate();
        EXPECT_NE(node.get_evaluation_problem().find(cause), std::string::npos) << node.get_evaluation_problem();
    }
}

TEST(Geometry_graph_nodes, random_int_covers_both_ends)
{
    const auto draw = [](const float minimum, const float maximum, const int index) -> int {
        Test_graph           test;
        Geometry_graph_node& random = test.add("random", {{"index", index}, {"minimum", minimum}, {"maximum", maximum}});
        test.graph.evaluate();
        return random.get_output(1).get_int(-1000);
    };
    std::set<int> drawn;
    std::set<int> reversed;
    for (int i = 0; i < 100; ++i) {
        drawn   .insert(draw(0.5f, 3.0f, i)); // 0 is below the minimum
        reversed.insert(draw(2.0f, -1.0f, i));
    }
    EXPECT_EQ(drawn,    (std::set<int>{1, 2, 3}));
    EXPECT_EQ(reversed, (std::set<int>{-1, 0, 1, 2}));
    EXPECT_EQ(draw(4.0f, 4.0f, 3), 4);
    EXPECT_EQ(draw(2.75f, 2.9f, 0), 3); // no whole number between them
    const float limit = 1.0e20f;
    static_cast<void>(draw(-limit, limit, 1));
    EXPECT_EQ(draw(limit, limit, 1), std::numeric_limits<int>::max());
}

namespace {

[[nodiscard]] auto to_matrix(const editor::Kit_frame& frame) -> glm::mat4
{
    return glm::mat4{glm::vec4{frame.x, 0.0f}, glm::vec4{frame.y, 0.0f}, glm::vec4{frame.z, 0.0f}, glm::vec4{frame.origin, 1.0f}};
}

} // anonymous namespace

TEST(Geometry_graph_nodes, frame_forms_are_the_kit_frames)
{
    using Form = editor::Frame_node::Frame_form;
    const glm::vec3 origin{1.0f, 2.0f, 3.0f};
    const glm::vec3 level{0.6f, 0.0f, 0.8f};
    const auto evaluate = [](const Form form, nlohmann::json parameters) -> glm::mat4 {
        parameters["form"]   = static_cast<int>(form);
        parameters["origin"] = {1.0f, 2.0f, 3.0f};
        Test_graph           test;
        Geometry_graph_node& frame = test.add("frame", parameters);
        test.graph.evaluate();
        return frame.get_output(0).get_mat4(glm::mat4{0.0f});
    };
    EXPECT_EQ(evaluate(Form::identity, nlohmann::json::object()), to_matrix(editor::Kit_frame{.origin = origin}));
    EXPECT_EQ(evaluate(Form::turned,  {{"direction", {0.6f, 0.0f, 0.8f}}}),       to_matrix(editor::make_kit_frame_turned (origin, level)));
    EXPECT_EQ(evaluate(Form::leaning, {{"lean_x", 0.25f}, {"lean_z", -0.5f}}),    to_matrix(editor::make_kit_frame_leaning(origin, glm::vec2{0.25f, -0.5f})));
    EXPECT_EQ(evaluate(Form::sloping, {{"slope", 0.75f}}),                        to_matrix(editor::make_kit_frame_sloping(origin, 0.75f)));
    EXPECT_EQ(evaluate(Form::rising,  {{"rise", 0.5f}}),                          to_matrix(editor::make_kit_frame_rising (origin, 0.5f)));
    EXPECT_EQ(evaluate(Form::along,   {{"direction", {0.6f, 0.0f, 0.8f}}}),       to_matrix(editor::make_kit_frame_along  (origin, level)));
    EXPECT_EQ(evaluate(Form::beam,    {{"direction", {0.6f, 0.0f, 0.8f}}}),       to_matrix(editor::make_kit_frame_beam   (origin, level)));
    // A direction is made unit, level for turned; without a length it is +X for turned and +Y for along.
    EXPECT_EQ(evaluate(Form::turned,  {{"direction", {4.0f, 5.0f, 0.0f}}}),       to_matrix(editor::make_kit_frame_turned (origin, glm::vec3{1.0f, 0.0f, 0.0f})));
    EXPECT_EQ(evaluate(Form::along,   {{"direction", {0.0f, 0.0f, 4.0f}}}),       to_matrix(editor::make_kit_frame_along  (origin, glm::vec3{0.0f, 0.0f, 1.0f})));
    EXPECT_EQ(evaluate(Form::turned,  {{"direction", {0.0f, 3.0f, 0.0f}}}),       to_matrix(editor::make_kit_frame_turned (origin, glm::vec3{1.0f, 0.0f, 0.0f})));
    EXPECT_EQ(evaluate(Form::along,   {{"direction", {0.0f, 0.0f, 0.0f}}}),       to_matrix(editor::make_kit_frame_along  (origin, glm::vec3{0.0f, 1.0f, 0.0f})));
}

TEST(Geometry_graph_nodes, frame_takes_its_arguments_from_links)
{
    using Form = editor::Frame_node::Frame_form;
    const glm::vec3 origin   {4.0f, 5.0f, 6.0f};
    const glm::vec3 direction{0.0f, 0.0f, 1.0f};
    const glm::mat4 expected[] = {
        to_matrix(editor::Kit_frame{.origin = origin}),
        to_matrix(editor::make_kit_frame_turned (origin, direction)),
        to_matrix(editor::make_kit_frame_leaning(origin, glm::vec2{0.1f, 0.2f})),
        to_matrix(editor::make_kit_frame_sloping(origin, 0.3f)),
        to_matrix(editor::make_kit_frame_rising (origin, 0.4f)),
        to_matrix(editor::make_kit_frame_along  (origin, direction))
    };
    for (int form = static_cast<int>(Form::identity); form <= static_cast<int>(Form::along); ++form) {
        Test_graph           test;
        Geometry_graph_node& frame = test.add("frame", {{"form", form}});
        test.connect(test.add("vector", {{"value", {4.0f, 5.0f, 6.0f}}}), frame, 0);
        test.connect(test.add("vector", {{"value", {0.0f, 0.0f, 1.0f}}}), frame, 1);
        for (int i = 0; i < 4; ++i) {
            test.connect(test.add("float", {{"value", 0.1f * static_cast<float>(i + 1)}}), frame, static_cast<std::size_t>(i) + 2);
        }
        test.graph.evaluate();
        for (int column = 0; column < 4; ++column) {
            for (int row = 0; row < 4; ++row) {
                EXPECT_FLOAT_EQ(frame.get_output(0).get_mat4()[column][row], expected[form][column][row]) << "form " << form;
            }
        }
    }
}

TEST(Geometry_graph_nodes, repeat_applies_the_step_once_more_each_time)
{
    Test_graph           test;
    Geometry_graph_node& box    = test.add("mesh_box");
    Geometry_graph_node& count  = test.add("integer", {{"value", 4}});
    Geometry_graph_node& step   = test.add("frame",   {{"form", 1}, {"origin", {0.0f, 0.5f, 1.0f}}, {"direction", {0.0f, 0.0f, 1.0f}}}); // a quarter turn
    Geometry_graph_node& repeat = test.add("repeat",  {{"count", 2}});
    Geometry_graph_node& solid  = test.add("realize");
    test.connect(box,    repeat, 0);
    test.connect(repeat, solid,  0);
    test.graph.evaluate();
    std::shared_ptr<editor::Geometry_instances> instances = repeat.get_output(0).get_instances();
    ASSERT_TRUE(instances);
    ASSERT_EQ(instances->entries.size(), 1u);
    EXPECT_EQ(instances->entries[0].geometry, box.get_output(0).get_geometry());
    EXPECT_EQ(instances->entries[0].transforms, (std::vector<glm::mat4>{glm::mat4{1.0f}, glm::mat4{1.0f}})); // by the parameter, no step

    test.connect(count, repeat, 1);
    test.connect(step,  repeat, 2);
    repeat.mark_dirty();
    test.graph.evaluate();
    instances = repeat.get_output(0).get_instances();
    ASSERT_TRUE(instances);
    ASSERT_EQ(instances->instance_count(), 4u);
    glm::mat4 expected{1.0f};
    for (const glm::mat4& transform : instances->entries[0].transforms) {
        EXPECT_EQ(transform, expected);
        expected = step.get_output(0).get_mat4() * expected;
    }
    EXPECT_EQ(solid.get_output(0).get_geometry()->get_mesh().facets.nb(), 4 * box.get_output(0).get_geometry()->get_mesh().facets.nb());
}

TEST(Geometry_graph_nodes, repeat_limits)
{
    Test_graph           test;
    Geometry_graph_node& box    = test.add("mesh_box");
    Geometry_graph_node& step   = test.add("frame",  {{"origin", {0.1f, 0.0f, 0.0f}}});
    Geometry_graph_node& repeat = test.add("repeat", {{"count", 0}});
    Geometry_graph_node& empty  = test.add("repeat", {{"count", 3}}); // no geometry
    test.connect(box,  repeat, 0);
    test.connect(step, repeat, 2);
    test.graph.evaluate();
    EXPECT_FALSE(repeat.get_output(0).has_value());
    EXPECT_FALSE(empty .get_output(0).has_value());
    repeat.read_parameters({{"count", -3}});
    test.graph.evaluate();
    EXPECT_FALSE(repeat.get_output(0).has_value());
    EXPECT_TRUE(repeat.get_warnings().empty());

    constexpr int limit = editor::Repeat_node::c_max_count;
    repeat.read_parameters({{"count", limit}});
    test.graph.evaluate();
    EXPECT_TRUE(repeat.get_warnings().empty());
    repeat.read_parameters({{"count", limit + 1}});
    test.graph.evaluate();
    ASSERT_EQ(repeat.get_output(0).get_instances()->instance_count(), static_cast<std::size_t>(limit));
    EXPECT_EQ(repeat.get_warnings().size(), 1u);
    // The rounding of the steps does not add up.
    EXPECT_FLOAT_EQ(repeat.get_output(0).get_instances()->entries[0].transforms.back()[3].x, static_cast<float>(limit - 1) * 0.1f);
}

TEST(Geometry_graph_nodes, transform_applies_its_matrix_after_its_own_values)
{
    const nlohmann::json values{{"translation", {1.0f, 0.0f, 0.0f}}, {"scale", {2.0f, 1.0f, 1.0f}}};
    Test_graph           test;
    Geometry_graph_node& box      = test.add("mesh_box");
    Geometry_graph_node& matrix   = test.add("frame", {{"form", 1}, {"origin", {0.0f, 5.0f, 0.0f}}, {"direction", {0.0f, 0.0f, 1.0f}}}); // x to z
    Geometry_graph_node& alone    = test.add("transform", values);
    Geometry_graph_node& both     = test.add("transform", values);
    Geometry_graph_node& identity = test.add("transform");
    test.connect(box,    alone,    0);
    test.connect(box,    both,     0);
    test.connect(box,    identity, 0);
    test.connect(matrix, both,     4);
    test.graph.evaluate();
    EXPECT_EQ(identity.get_output(0).get_geometry(), box.get_output(0).get_geometry());
    const GEO::Mesh& source  = box  .get_output(0).get_geometry()->get_mesh();
    const GEO::Mesh& own     = alone.get_output(0).get_geometry()->get_mesh();
    const GEO::Mesh& applied = both .get_output(0).get_geometry()->get_mesh();
    for (const GEO::index_t vertex : source.vertices) {
        const GEO::vec3f p = erhe::geometry::get_pointf(source.vertices,  vertex);
        const GEO::vec3f o = erhe::geometry::get_pointf(own.vertices,     vertex);
        const GEO::vec3f a = erhe::geometry::get_pointf(applied.vertices, vertex);
        EXPECT_EQ((glm::vec3{o.x, o.y, o.z}), (glm::vec3{(2.0f * p.x) + 1.0f, p.y, p.z}));
        EXPECT_EQ((glm::vec3{a.x, a.y, a.z}), glm::vec3(matrix.get_output(0).get_mat4() * glm::vec4{o.x, o.y, o.z, 1.0f}));
    }
}

TEST(Geometry_graph_nodes, transform_carries_every_attribute)
{
    Test_graph           test;
    Geometry_graph_node& box  = test.add("mesh_box");
    Geometry_graph_node& move = test.add("transform", {{"translation", {1.0f, 2.0f, 3.0f}}, {"rotation", {0.0f, 90.0f, 0.0f}}});
    test.connect(box, move, 0);
    test.graph.evaluate();
    // The box is the test's own: written before the transform runs again.
    erhe::geometry::Geometry& source = *box.get_output(0).get_geometry();
    GEO::Mesh&                mesh   = source.get_mesh();
    {
        GEO::Attribute<int>         slots  {mesh.facets       .attributes(), "kit_slot"};
        GEO::Attribute<float>       weights{mesh.vertices     .attributes(), "custom_weight"};
        GEO::Attribute<GEO::vec2f>  periods{mesh.facets       .attributes(), "kit_texture_period"};
        GEO::Attribute<GEO::vec3f>  points {mesh.facet_corners.attributes(), "custom_point"};
        for (const GEO::index_t facet : mesh.facets) {
            slots  [facet] = static_cast<int>(facet) + 3;
            periods[facet] = GEO::vec2f{static_cast<float>(facet), 0.5f};
        }
        for (const GEO::index_t vertex : mesh.vertices) {
            weights[vertex] = 0.25f * static_cast<float>(vertex);
        }
        for (const GEO::index_t corner : mesh.facet_corners) {
            points[corner] = GEO::vec3f{static_cast<float>(corner), 1.0f, 2.0f};
        }
    }
    move.mark_dirty();
    test.graph.evaluate();
    const GEO::Mesh& moved = move.get_output(0).get_geometry()->get_mesh();
    ASSERT_NE(&moved, &mesh);
    ASSERT_TRUE(moved.facets       .attributes().is_defined("kit_slot"));
    ASSERT_TRUE(moved.facets       .attributes().is_defined("kit_texture_period"));
    ASSERT_TRUE(moved.vertices     .attributes().is_defined("custom_weight"));
    ASSERT_TRUE(moved.facet_corners.attributes().is_defined("custom_point"));
    const GEO::Attribute<int>        slots  {moved.facets       .attributes(), "kit_slot"};
    const GEO::Attribute<GEO::vec2f> periods{moved.facets       .attributes(), "kit_texture_period"};
    const GEO::Attribute<float>      weights{moved.vertices     .attributes(), "custom_weight"};
    const GEO::Attribute<GEO::vec3f> points {moved.facet_corners.attributes(), "custom_point"};
    for (const GEO::index_t facet : moved.facets) {
        EXPECT_EQ(slots[facet], static_cast<int>(facet) + 3);
        EXPECT_EQ(periods[facet].x, static_cast<float>(facet));
    }
    for (const GEO::index_t vertex : moved.vertices) {
        EXPECT_EQ(weights[vertex], 0.25f * static_cast<float>(vertex));
    }
    for (const GEO::index_t corner : moved.facet_corners) {
        EXPECT_EQ(points[corner].x, static_cast<float>(corner)); // copied as it is, not transformed
        EXPECT_EQ(points[corner].z, 2.0f);
    }
}

TEST(Geometry_graph_nodes, an_expression_keeps_its_formula_until_a_better_one)
{
    Test_graph           test;
    Geometry_graph_node& number     = test.add("float", {{"value", 3.0f}});
    Geometry_graph_node& expression = test.add("expression", {{"formula", "clamp(a * b, c, 10) + e"}, {"b", 4.0f}, {"c", 1.0f}, {"e", 0.5f}});
    Geometry_graph_node& after      = test.add("math", {{"a", 100.0f}});
    test.connect(number,     expression, 0);
    test.connect(expression, after,      0);
    test.graph.evaluate();
    EXPECT_EQ(expression.get_output(0).get_float(), 10.5f);
    EXPECT_TRUE(expression.get_warnings().empty());

    // A text that is no formula, from a file or a script and through the property.
    for (const char* const text : {"a +", "x", "", "a, b"}) {
        EXPECT_FALSE(expression.refuse_parameters({{"formula", text}}).empty()) << text;
        expression.read_parameters({{"formula", text}, {"b", 1.0f}});
        test.graph.evaluate();
        EXPECT_EQ(expression.get_output(0).get_float(), 10.5f) << text;
        ASSERT_EQ(expression.get_warnings().size(), 1u);
        EXPECT_NE(expression.get_warnings().front().find("the node keeps 'clamp(a * b, c, 10) + e'"), std::string::npos) << expression.get_warnings().front();
        std::string error;
        EXPECT_FALSE(expression.validate_value(editor::Expression_node::formula_property, std::string{text}, error));
        EXPECT_FALSE(error.empty());
    }
    EXPECT_FALSE(expression.refuse_parameters({{"formula", std::string(2000, '(')}}).empty());
    EXPECT_FALSE(expression.refuse_parameters({{"formul", "a"}}).empty());
    EXPECT_FALSE(expression.refuse_parameters({{"a", "1"}}).empty());
    expression.set_value(editor::Expression_node::formula_property, std::string{"a - b"});
    test.graph.evaluate();
    EXPECT_EQ(expression.get_output(0).get_float(), -1.0f);
    EXPECT_TRUE(expression.get_warnings().empty());

    // No result: no value, which the next node replaces by its constant, and a message.
    for (const auto& [formula, message] : std::initializer_list<std::pair<const char*, const char*>>{
        {"a / (a - 3)", "No output: the result is inf"}, {"sqrt(-a)", "No output: the result is"}, {"a ^ 400", "No output: the result is inf"}
    }) {
        expression.read_parameters({{"formula", formula}});
        test.graph.evaluate();
        EXPECT_FALSE(expression.get_output(0).has_value()) << formula;
        EXPECT_EQ(after.get_output(0).get_float(), 100.0f);
        ASSERT_EQ(expression.get_warnings().size(), 1u) << formula;
        EXPECT_NE(expression.get_warnings().front().find(message), std::string::npos) << expression.get_warnings().front();
        EXPECT_FALSE(expression.get_evaluation_problem().empty());
    }
    // An input that is not finite, as a computed one can be, matters where the formula reads it.
    number.read_parameters({{"value", std::numeric_limits<float>::infinity()}});
    expression.read_parameters({{"formula", "min(a, 2)"}});
    test.graph.evaluate();
    EXPECT_EQ(expression.get_evaluation_problem(), "the input a is inf");
    expression.read_parameters({{"formula", "min(b, 2)"}});
    test.graph.evaluate();
    EXPECT_EQ(expression.get_output(0).get_float(), 2.0f);
}

namespace {

[[nodiscard]] auto make_inputs(const std::vector<std::pair<std::string, float>>& inputs) -> nlohmann::json
{
    nlohmann::json result = nlohmann::json::array();
    for (const auto& [name, value] : inputs) {
        result.push_back(nlohmann::json{{"name", name}, {"value", value}});
    }
    return result;
}

[[nodiscard]] auto make_rows(const std::vector<std::string>& rows) -> nlohmann::json
{
    return nlohmann::json(rows);
}

} // anonymous namespace

TEST(Geometry_graph_nodes, formulas_read_the_inputs_and_the_rows_above)
{
    Test_graph           test;
    Geometry_graph_node& number   = test.add("float", {{"value", 3.0f}});
    Geometry_graph_node& formulas = test.add("formulas", {
        {"inputs", make_inputs({{"height", 0.0f}, {"twice", 2.0f}})},
        {"rows", make_rows({"half = height / 2", "int n = half * twice + 0.6", "bool is_high = gt(height, 2.5)", "vec3 at = half; n; is_high", "next = n + half"})}
    });
    test.connect(number, formulas, 0);
    test.graph.evaluate();
    EXPECT_EQ(formulas.get_output(0), (editor::Geometry_payload{.value = 1.5f}));
    EXPECT_EQ(formulas.get_output(1), (editor::Geometry_payload{.value = 4}));
    EXPECT_EQ(formulas.get_output(2), (editor::Geometry_payload{.value = true}));
    EXPECT_EQ(formulas.get_output(3), (editor::Geometry_payload{.value = glm::vec3{1.5f, 4.0f, 1.0f}}));
    EXPECT_EQ(formulas.get_output(4), (editor::Geometry_payload{.value = 5.5f}));
    EXPECT_TRUE(formulas.get_warnings().empty());

    // A row reads what an output gives: the float, not the double behind it.
    formulas.read_parameters({{"rows", make_rows({"third = height / 9", "same = eq(third, height / 9)"})}});
    test.graph.evaluate();
    EXPECT_EQ(formulas.get_output(1).get_float(), 0.0f);
}

TEST(Geometry_graph_nodes, formulas_read_ints_bools_and_the_components_of_a_vec3)
{
    Test_graph           test;
    Geometry_graph_node& number   = test.add("float", {{"value", 3.0f}});
    Geometry_graph_node& large    = test.add("integer", {{"value", 16777217}}); // no float has it
    Geometry_graph_node& compare  = test.add("compare", {{"operation", 2}, {"b", 1.0f}});
    Geometry_graph_node& formulas = test.add("formulas", {
        {"inputs", {{{"name", "large"}, {"type", "int"}, {"value", 2}}, {{"name", "is_on"}, {"type", "bool"}, {"value", false}}, {{"name", "x"}, {"value", 0.5f}}}},
        {"rows", {"int next = large - 16777210", "picked = select(is_on, 1, 2)", "vec3 p = x; 2 * x; x / 3", "sum = p.x + 10 * p.y", "same = eq(p.z, single(x / 3))", "vec3 q = p.z; p.y; p.x"}}
    });
    test.graph.evaluate();
    EXPECT_EQ(formulas.get_output(1).get_float(), 2.0f);
    EXPECT_EQ(formulas.get_output(3).get_float(), 10.5f);
    EXPECT_EQ(formulas.get_output(4).get_float(), 1.0f);
    EXPECT_EQ(formulas.get_output(5).get_vec3(), (glm::vec3{0.5f / 3.0f, 1.0f, 0.5f}));
    test.connect(number,  compare,  0);
    test.connect(large,   formulas, 0);
    test.connect(compare, formulas, 1);
    compare.mark_dirty(); // its sink too
    test.graph.evaluate();
    EXPECT_EQ(formulas.get_output(0).get_int(), 7);
    EXPECT_EQ(formulas.get_output(1).get_float(), 1.0f);
    EXPECT_FALSE(formulas.refuse_parameters({{"inputs", {{{"name", "large"}}, {{"name", "is_on"}, {"type", "bool"}}, {{"name", "x"}}}}}).empty()); // a linked type
    const std::string before = formulas.dump_parameters();
    formulas.read_parameters(nlohmann::json::parse(before));
    EXPECT_EQ(formulas.dump_parameters(), before);
}

TEST(Geometry_graph_nodes, a_node_tells_what_parameters_it_refused_until_it_changes)
{
    Test_graph test;
    for (const char* const type : {"formulas", "formula_profile", "formula_points", "point_at", "extrusion", "loft", "sweep", "bored_plate", "ring_wall", "faces", "weld", "rock_piece", "stone", "rock_shaft", "rock_face", "grid_solid", "loft_lengths", "loft_slope", "hex_lattice", "limit_rise", "trunk", "limb", "stem", "tube", "leaf_arc", "ribbon", "frond", "pointed_leaf", "foliage_clump", "foliage_tier", "leaf", "leaf_shell", "wind_branch", "leaf_coordinate", "check", "box", "lathe", "shape_output"}) {
        Geometry_graph_node& node = test.add(type);
        EXPECT_EQ(node.get_refused_parameters(), "") << type;
        node.read_parameters({{"no_such_field", 1}});
        EXPECT_EQ(node.get_refused_parameters(), "Not changed: there is no field 'no_such_field'") << type;
        node.read_parameters(nlohmann::json::object());
        EXPECT_EQ(node.get_refused_parameters(), "") << type;
    }
}

TEST(Geometry_graph_nodes, formulas_that_are_refused_leave_the_node_as_it_was)
{
    Test_graph           test;
    Geometry_graph_node& formulas = test.add("formulas", {{"inputs", make_inputs({{"a", 2.0f}})}, {"rows", make_rows({"x = a * 2"})}});
    const std::string    before   = formulas.dump_parameters();
    std::vector<std::string> many;
    for (int i = 0; i < 33; ++i) {
        many.push_back("r" + std::to_string(i) + " = 1");
    }
    const std::vector<std::pair<nlohmann::json, const char*>> cases{
        {{{"rows", make_rows({"x"})}},                              "'x' is not 'name = formula'"},
        {{{"rows", make_rows({"x = a +"})}},                        "the row 'x': syntax error"},
        {{{"rows", make_rows({"x = y", "y = a"})}},                 "the row 'x': syntax error"}, // only the rows above
        {{{"rows", make_rows({"x = a", "x = 2"})}},                 "two of the name 'x'"},
        {{{"rows", make_rows({"a = 2"})}},                          "two of the name 'a'"},
        {{{"rows", make_rows({"vec3 p = 1; 2; 3", "p = 1"})}},      "two of the name 'p'"},
        {{{"rows", make_rows({"vec3 p = 1; 2; 3", "q = p"})}},      "'p' is a vec3: read p.x, p.y or p.z"},
        {{{"rows", make_rows({"vec3 p = 1; 2; 3", "q = p.w"})}},    "'p' is a vec3"},
        {{{"rows", make_rows({"pi = 3"})}},                         "'pi' is a function or constant"},
        {{{"rows", make_rows({"min = 3"})}},                        "'min' is a function or constant"},
        {{{"rows", make_rows({"a__x = 3"})}},                       "two _ side by side"},
        {{{"inputs", {{{"name", "e"}}}}},                           "'e' is a function or constant"},
        {{{"inputs", {{{"name", "a"}, {"type", "vec3"}}}}},         "'inputs' must be"},
        {{{"inputs", {{{"name", "a"}, {"type", "int"}, {"value", 0.5f}}}}},  "'inputs' must be"},
        {{{"inputs", {{{"name", "a"}, {"type", "bool"}, {"value", 1}}}}},    "'inputs' must be"},
        {{{"rows", make_rows({"vec3 p = 1; 2"})}},                  "has 2 formulas"},
        {{{"rows", make_rows({"x = 1; 2"})}},                       "has 2 formulas"},
        {{{"rows", make_rows({"vec2 p = 1"})}},                     "'vec2' is no type"},
        {{{"rows", make_rows({"2x = 1"})}},                         "'2x' is no name"},
        {{{"rows", make_rows({"int = 1"})}},                        "'int' is a type"},
        {{{"rows", make_rows({"x = 1, 2"})}},                       "more than one formula"},
        {{{"rows", many}},                               "33 rows"},
        {{{"inputs", nlohmann::json::array()}},          "the row 'x': syntax error"}, // it reads a
        {{{"inputs", {{{"name", "a"}, {"valu", 1}}}}},   "'inputs' must be"},
        {{{"row", nlohmann::json::array()}},             "no field 'row'"}
    };
    for (const auto& [parameters, message] : cases) {
        EXPECT_NE(formulas.refuse_parameters(parameters).find(message), std::string::npos) << parameters.dump() << ": " << formulas.refuse_parameters(parameters);
        formulas.read_parameters(parameters);
        EXPECT_EQ(formulas.dump_parameters(), before) << parameters.dump();
    }
    test.graph.evaluate();
    EXPECT_EQ(formulas.get_output(0).get_float(), 4.0f);

    // No value: the rows above keep theirs.
    formulas.read_parameters({{"rows", make_rows({"x = a", "y = 1 / (a - 2)", "z = 1"})}});
    test.graph.evaluate();
    EXPECT_EQ   (formulas.get_output(0).get_float(), 2.0f);
    EXPECT_FALSE(formulas.get_output(1).has_value());
    EXPECT_EQ   (formulas.get_evaluation_problem(), "the row 'y' is inf");
    ASSERT_EQ   (formulas.get_warnings().size(), 1u);
    formulas.read_parameters({{"rows", make_rows({"int y = 1e12"})}});
    test.graph.evaluate();
    EXPECT_NE(formulas.get_evaluation_problem().find("no int"), std::string::npos);
}

TEST(Geometry_graph_nodes, links_of_formulas_follow_their_names)
{
    Test_graph           test;
    Geometry_graph_node& one      = test.add("float", {{"value", 1.0f}});
    Geometry_graph_node& two      = test.add("float", {{"value", 2.0f}});
    Geometry_graph_node& formulas = test.add("formulas", {{"inputs", make_inputs({{"a", 0.0f}, {"b", 0.0f}, {"c", 0.0f}})}, {"rows", make_rows({"x = a * 10", "y = b * 10", "z = 7"})}});
    Geometry_graph_node& vector   = test.add("vector");
    test.connect(one,      formulas, 0);
    test.connect(two,      formulas, 1);
    test.connect(formulas, vector,   0, 0);
    test.connect(formulas, vector,   1, 1);
    const std::string before   = formulas.dump_parameters();
    const auto        get_both = [&]() {
        test.graph.evaluate();
        return glm::vec2{vector.get_output(0).get_vec3()};
    };
    EXPECT_EQ(get_both(), (glm::vec2{10.0f, 20.0f}));

    // Another order of both lists, and one more in front.
    formulas.read_parameters({{"inputs", make_inputs({{"n", 0.0f}, {"b", 0.0f}, {"a", 0.0f}})}, {"rows", make_rows({"y = b * 10", "w = n", "x = a * 10"})}});
    EXPECT_EQ(get_both(), (glm::vec2{10.0f, 20.0f}));
    EXPECT_EQ(formulas.get_input_pins()[2].get_links().size(), 1u);
    formulas.read_parameters(nlohmann::json::parse(before)); // an undo
    EXPECT_EQ(formulas.dump_parameters(), before);
    EXPECT_EQ(get_both(), (glm::vec2{10.0f, 20.0f}));

    // A new name in the place of the old one is a rename.
    formulas.read_parameters({{"inputs", make_inputs({{"first", 0.0f}, {"b", 0.0f}})}, {"rows", make_rows({"x = first * 10", "other = b * 10"})}});
    EXPECT_EQ(get_both(), (glm::vec2{10.0f, 20.0f}));
    EXPECT_EQ(formulas.get_output_pins()[1].get_name(), "other");
    EXPECT_EQ(formulas.get_output_pins()[1].get_links().size(), 1u);

    // A linked pin does not go, nor change its type.
    EXPECT_NE(formulas.refuse_parameters({{"rows", make_rows({"x = first"})}}).find("the row 'other' is linked"), std::string::npos);
    EXPECT_NE(formulas.refuse_parameters({{"rows", make_rows({"int x = first", "other = b"})}}).find("the row 'x' is linked"), std::string::npos);
    EXPECT_NE(formulas.refuse_parameters({{"inputs", make_inputs({{"first", 0.0f}})}, {"rows", make_rows({"x = first", "other = 1"})}}).find("the input 'b' is linked"), std::string::npos);
    EXPECT_EQ(get_both(), (glm::vec2{10.0f, 20.0f}));
}

// The sum and the least value a list carries to its last index are numbers for a node after it.
TEST(Geometry_graph_nodes, a_point_of_a_list_gives_its_coordinates)
{
    Test_graph           test;
    Geometry_graph_node& list  = test.add("formula_points", {{"count", 5}, {"rows", {
        "size = abs(i - 3) + 1", "sum = sum + size", "least = select(eq(i, 0), size, min(least, size))", "sum; least; i"
    }}});
    Geometry_graph_node& index = test.add("integer", {{"value", 1}});
    Geometry_graph_node& last  = test.add("point_at");
    Geometry_graph_node& other = test.add("point_at", {{"index", 4}});
    Geometry_graph_node& twice = test.add("math", {{"operation", static_cast<int>(Math_node::Math_operation::multiply)}, {"b", 2.0f}});
    const auto get_point = [](const Geometry_graph_node& node) { return glm::vec3{node.get_output(0).get_float(), node.get_output(1).get_float(), node.get_output(2).get_float()}; };
    test.connect(list,  last,  0);
    test.connect(list,  other, 0);
    test.connect(last,  twice, 0);
    test.graph.evaluate();
    EXPECT_EQ(get_point(last),  (glm::vec3{12.0f, 1.0f, 4.0f})); // -1 is the last
    EXPECT_EQ(get_point(other), (glm::vec3{12.0f, 1.0f, 4.0f}));
    EXPECT_EQ(twice.get_output(0).get_float(), 24.0f);
    test.connect(index, other, 1);
    other.mark_dirty();
    test.graph.evaluate();
    EXPECT_EQ(get_point(other), (glm::vec3{7.0f, 3.0f, 1.0f})); // the link, not the field
    const std::string before = last.dump_parameters();
    last.read_parameters({{"index", -5}});
    test.graph.evaluate();
    EXPECT_EQ(get_point(last), (glm::vec3{4.0f, 4.0f, 0.0f}));
    last.read_parameters(nlohmann::json::parse(before)); // an undo
    test.graph.evaluate();
    EXPECT_EQ(get_point(last), (glm::vec3{12.0f, 1.0f, 4.0f}));
}

TEST(Geometry_graph_nodes, a_point_that_is_not_there_gives_no_output_and_says_why)
{
    Test_graph           test;
    Geometry_graph_node& list = test.add("formula_points", {{"count", 3}, {"rows", {"i; 0; 0"}}});
    Geometry_graph_node& node = test.add("point_at");
    const auto expect_problem = [&test, &node](const std::string& problem) {
        test.graph.evaluate();
        EXPECT_EQ(node.get_evaluation_problem(), problem);
        EXPECT_EQ(node.get_warnings().size(), problem.empty() ? 0u : 1u);
        for (std::size_t i = 0; i < 3; ++i) {
            EXPECT_EQ(node.get_output(i).has_value(), problem.empty()) << i;
        }
    };
    expect_problem("there is no list of points");
    test.connect(list, node, 0);
    node.mark_dirty();
    expect_problem("");
    for (const int index : {3, -4, std::numeric_limits<int>::max(), -std::numeric_limits<int>::max()}) {
        node.read_parameters({{"index", index}});
        expect_problem(fmt::format("the list has 3 points and none at {}", index));
    }
    node.read_parameters({{"index", 2}});
    expect_problem("");
    list.read_parameters({{"count", 0}});
    expect_problem("the list has 0 points and none at 2");
    list.read_parameters({{"count", 3}, {"rows", {"1 / i; 0; 0"}}});
    expect_problem("there is no list of points");
    for (const nlohmann::json& bad : {nlohmann::json{{"index", 1.5f}}, nlohmann::json{{"index", "last"}}, nlohmann::json{{"point", 1}}}) {
        EXPECT_FALSE(node.refuse_parameters(bad).empty()) << bad;
        node.read_parameters(bad);
        EXPECT_NE(node.get_refused_parameters(), "") << bad;
        EXPECT_EQ(node.dump_parameters(), nlohmann::json({{"index", 2}}).dump()) << bad;
    }
}

TEST(Geometry_graph_nodes, links_of_a_formula_profile_follow_its_inputs)
{
    Test_graph           test;
    Geometry_graph_node& one     = test.add("float", {{"value", 1.0f}});
    Geometry_graph_node& two     = test.add("float", {{"value", 2.0f}});
    Geometry_graph_node& count   = test.add("integer", {{"value", 2}});
    Geometry_graph_node& profile = test.add("formula_profile", {{"inputs", make_inputs({{"wide", 0.0f}, {"high", 0.0f}})}, {"rows", {"wide; high * i"}}});
    test.connect(count, profile, 1);
    test.connect(one,   profile, 2);
    test.connect(two,   profile, 3);
    const std::string before      = profile.dump_parameters();
    const auto        expect_last = [&](const float x, const float y) {
        test.graph.evaluate();
        ASSERT_TRUE(profile.get_output(0).get_profile()) << profile.get_evaluation_problem();
        EXPECT_EQ(profile.get_output(0).get_profile()->points, (std::vector<glm::vec2>{{x, 0.0f}, {x, y}}));
    };
    expect_last(1.0f, 2.0f);
    profile.read_parameters({{"inputs", make_inputs({{"high", 0.0f}, {"more", 0.0f}, {"wide", 0.0f}})}}); // moved
    expect_last(1.0f, 2.0f);
    profile.read_parameters(nlohmann::json::parse(before)); // an undo
    EXPECT_EQ(profile.dump_parameters(), before);
    expect_last(1.0f, 2.0f);
    profile.read_parameters({{"inputs", make_inputs({{"broad", 0.0f}, {"high", 0.0f}})}, {"rows", {"broad; high * i"}}}); // renamed
    expect_last(1.0f, 2.0f);
    for (const auto& [parameters, message] : std::initializer_list<std::pair<nlohmann::json, const char*>>{
        {{{"inputs", make_inputs({{"broad", 0.0f}})}, {"rows", {"broad; 0"}}}, "the input 'high' is linked"},
        {{{"inputs", make_inputs({{"broad", 0.0f}, {"high", 0.0f}, {"i", 0.0f}})}}, "two of the name 'i'"},
        {{{"inputs", make_inputs({{"broad", 0.0f}, {"high", 0.0f}, {"count", 0.0f}})}}, "'count' is an input the node has"},
        {{{"inputs", make_inputs({{"broad", 0.0f}, {"high", 0.0f}, {"e", 0.0f}})}}, "'e' is a function or constant"}
    }) {
        EXPECT_NE(profile.refuse_parameters(parameters).find(message), std::string::npos) << profile.refuse_parameters(parameters);
    }
}

TEST(Geometry_graph_nodes, parameters_round_trip)
{
    const std::pair<const char*, nlohmann::json> cases[] = {
        {"bool",         {{"value", true}}},
        {"components",   {{"value", {1.0f, 2.0f, 3.0f}}}},
        {"compare",      {{"operation", 3}, {"a", 1.5f}, {"b", 2.5f}}},
        {"switch_vec3",  {{"index", 4}}},
        {"random",       {{"seed", 9}, {"stream", "turn"}, {"index", 3}, {"minimum", -1.0f}, {"maximum", 2.0f}}},
        {"expression",   {{"formula", "b - h"}, {"a", 0.0f}, {"b", 1.5f}, {"c", 0.0f}, {"d", 0.0f}, {"e", 0.0f}, {"f", 0.0f}, {"g", 0.0f}, {"h", 2.5f}}},
        {"frame",        {{"form", 2}, {"origin", {1.0f, 2.0f, 3.0f}}, {"direction", {0.0f, 1.0f, 0.0f}}, {"lean_x", 0.5f}, {"lean_z", 0.25f}, {"slope", 1.0f}, {"rise", 2.0f}}},
        {"repeat",       {{"count", 12}}},
        {"formula_profile", {{"rows", {"a + i; b", "0.5; n; 2"}}, {"count", 3}, {"inputs", {{{"name", "a"}, {"value", 0.5f}}, {{"name", "b"}, {"type", "int"}, {"value", 2}}}}}},
        {"formula_points", {{"rows", {"int k = i % 2", "if k: a + p.x; j; m"}}, {"count", 3}, {"around", 5}, {"inputs", {{{"name", "a"}, {"value", 0.5f}}}}}},
        {"point_at",     {{"index", -3}}},
        {"loft",         {{"ring_points", 6}, {"first_end", "point"}, {"last_end", "open"}, {"first_point", {1.0f, 2.0f, 3.0f}}, {"last_point", {4.0f, 5.0f, 6.0f}}, {"map", "along"},
                          {"around", "widest_cell"}, {"around_length", 2.5f}, {"along", "profile"}, {"along_length", 1.5f}, {"seam_point", 3}, {"cells", "1 + j % 2"}, {"hard_rings", "eq(i, 1)"}, {"hard_lines", "eq(j, 0)"},
                          {"pieces", {{0, "i+1", 3}}}, {"piece_count", 2}, {"slot", 1}, {"first_slot", 2}, {"last_slot", -1}}},
        {"sweep",        {{"side", {1.0f, 0.0f, 0.0f}}, {"up", {0.0f, 0.0f, 1.0f}}, {"side_scale", -0.25f}, {"up_scale", 0.5f}, {"cell", "diagonal_b"}, {"shading", "smooth"}, {"along", "longest_cell"}, {"slot", 2}}},
        {"faces",        {{"rows", {"int s = i", "if gt(i, 0): slot s: 0; 1; k", "planar 0; k; 3", "hard 0; 1"}}, {"count", 2}, {"around", 3}, {"inputs", {{{"name", "k"}, {"type", "int"}, {"value", 2}}}},
                          {"map", "given"}, {"edges", "around_faces"}, {"map_space", "piece"}, {"s_period", 2.0f}, {"t_period", 0.5f}, {"slot", 3}}},
        {"weld",         {{"edges", "named"}}},
        {"bored_plate",  {{"bore", 0.5f}, {"low_y", -1.0f}, {"high_y", 2.0f}, {"slot", 3}}},
        {"ring_wall",    {{"low_y", -1.0f}, {"high_y", 2.0f}, {"clearance", 0.25f}, {"slot", 3}}},
        {"rock_piece",   {{"origin", {1.0f, 2.0f, 3.0f}}, {"size", 2.0f}, {"turn", 0.25f}, {"roughness", 0.75f}, {"least_sides", 5}, {"side_choices", 2}, {"height", 0.5f}, {"depth", 0.25f}, {"flare", 0.0f},
                          {"dip", 1.0f}, {"lean", 0.5f}, {"top_tilt", 0.125f}, {"crown", 0.0f}, {"fracture", 3}, {"seed", 1000000001}, {"first_draw", 9}, {"stream", "hill rocks"}, {"slot", 2}}},
        {"stone",        {{"origin", {1.0f, 2.0f, 3.0f}}, {"size", 2.0f}, {"height", 0.75f}, {"turn", 0.25f}, {"roughness", 0.75f}, {"least_sides", 6}, {"side_choices", 3}, {"depth", 0.25f}, {"base", 0.5f},
                          {"least_chamfer", 0.125f}, {"most_chamfer", 0.375f}, {"variation", 0.25f}, {"dip", 1.0f}, {"lean", 0.5f}, {"top_tilt", 0.125f}, {"crown", 0.0f}, {"fracture", 3}, {"tilt", 0.5f},
                          {"tilt_azimuth", 1.5f}, {"seed", 3}, {"first_draw", 9}, {"stream", "a"}, {"slot", 2}}},
        {"rock_shaft",   {{"columns", 9}, {"radius", 2.0f}, {"height", 3.0f}, {"lean", 0.25f}, {"roughness", 0.75f}, {"ledge_depth", 0.125f}, {"least_ledge", 30.0f}, {"most_ledge", 90.0f}, {"top_shift", 0.5f},
                          {"apex_rise", 0.25f}, {"apex_drift", 0.5f}, {"shelf_slot", 1}, {"top_slot", 2}, {"seed", 3}, {"first_draw", 9}, {"stream", "a"}, {"cell_stream", "b"}, {"ledge_stream", "c"}, {"slot", 3}}},
        {"rock_face",    {{"columns", 9}, {"length", 2.0f}, {"relief", 0.25f}, {"side_jitter", 0.125f}, {"noise", 0.5f}, {"bulge_weight", 1.5f}, {"patch_width", 3}, {"rim", 0.25f}, {"least_z", -1.0f},
                          {"seed", 3}, {"first_draw", 9}, {"stream", "a"}}},
        {"grid_solid",   {{"side", "ground"}, {"row_points", 7}, {"end", -1.0f}, {"top_slot", 2}, {"slot", 1}}},
        {"loft_lengths", {{"ring_points", 7}, {"wrap", "open"}}},
        {"loft_slope",   {{"ring_points", 7}, {"first_ring", 1}, {"last_point", {1.0f, 2.0f, 3.0f}}, {"last_end", "open"}}},
        {"hex_lattice",  {{"radius", 2.0f}, {"spacing", 0.25f}, {"most", 9}}},
        {"limit_rise",   {{"reach", 2.0f}, {"rise", 0.25f}}},
        {"trunk",        {{"height", 3.0f}, {"radius", 0.5f}, {"bend", {1.0f, 0.0f, 2.0f}}, {"detail", 0.5f}, {"seed", 2}, {"first_draw", 3}, {"stream", ""}, {"slot", 1}}},
        {"limb",         {{"start", {1.0f, 2.0f, 3.0f}}, {"elbow", {4.0f, 5.0f, 6.0f}}, {"end", {7.0f, 8.0f, 9.0f}}, {"start_radius", 0.5f}, {"elbow_radius", 0.25f}, {"end_radius", 0.125f}, {"sides", 9},
                          {"weight", "along"}, {"slot", 3}}},
        {"foliage_clump", {{"center", {1.0f, 2.0f, 3.0f}}, {"radii", {4.0f, 5.0f, 6.0f}}, {"carrier", {7.0f, 8.0f, 9.0f}}, {"detail", 2.0f}, {"base", "flat"}, {"seed", 3}, {"first_draw", 4}, {"stream", "a"}, {"slot", 5}}},
        {"foliage_tier", {{"base", {1.0f, 2.0f, 3.0f}}, {"radius", 2.0f}, {"height", 3.0f}, {"droop", 0.5f}, {"phase", 0.25f}, {"detail", 2.0f}, {"seed", 3}, {"first_draw", 4}, {"stream", "a"}, {"slot", 5}}},
        {"leaf",         {{"base", {1.0f, 2.0f, 3.0f}}, {"base_handle", {4.0f, 5.0f, 6.0f}}, {"tip_handle", {7.0f, 8.0f, 9.0f}}, {"tip", {0.0f, 1.0f, 0.0f}}, {"width", 0.5f}, {"thickness", 0.25f}, {"base_width", 0.5f},
                          {"widest_at", 0.25f}, {"widest_end", 0.75f}, {"fold", 0.5f}, {"roll", 1.0f}, {"steps", 7}, {"across", 3}, {"flutter", 0.5f}, {"section", "folded"}, {"weight", "along"}, {"flutters", "across"}, {"slot", 1}}},
        {"leaf_shell",   {{"direction", {0.0f, 0.0f, 1.0f}}, {"normal", {1.0f, 0.0f, 0.0f}}, {"thickness", 0.5f}, {"floor", 0.25f}, {"image_from", -0.5f}, {"image_to", 2.0f}, {"image_half_width", 1.5f},
                          {"flutter", 0.5f},                           {"rim", "open"}, {"folds", "first"}, {"ground", "over_floor"}, {"slot", 1}}},
        {"stem",         {{"height", 3.0f}, {"radius", 0.5f}, {"sides", 9}, {"lean", {1.0f, 0.0f, 2.0f}}, {"scales", 0.25f}, {"detail", 0.5f}, {"seed", 2}, {"first_draw", 3}, {"stream", "a"}, {"slot", 1}}},
        {"tube",         {{"axis", "line"}, {"start", {1.0f, 2.0f, 3.0f}}, {"start_handle", {4.0f, 5.0f, 6.0f}}, {"end_handle", {7.0f, 8.0f, 9.0f}}, {"end", {0.0f, 1.0f, 0.0f}}, {"radius", 0.5f}, {"sides", 9}, {"steps", 3},
                          {"widest", 1.5f}, {"weight", "along"}, {"slot", 1}}},
        {"leaf_arc",     {{"base", {1.0f, 2.0f, 3.0f}}, {"azimuth", 0.5f}, {"length", 2.0f}, {"elevation", 0.25f}, {"end_elevation", -0.5f}, {"power", 1.5f}, {"roll", 0.125f}, {"twist", 0.75f}, {"lowest", 0.5f},
                          {"steps", 10}, {"at", 0.25f}, {"fall", "over_lowest"}}},
        {"ribbon",       {{"scale", 0.5f}, {"detail", 2.0f}, {"least_stations", 4}, {"section", "ridged"}, {"skin", "round"}, {"foot", "on_ground"}, {"weight", "along"}, {"slot", 1}}},
        {"frond",        {{"rachis_width", 0.5f}, {"leaflet_width", 0.25f}, {"rise", 0.125f}, {"sag", 0.75f}, {"flutter", 0.5f}, {"weight", "along"}, {"slot", 1}}},
        {"pointed_leaf", {{"base", {1.0f, 2.0f, 3.0f}}, {"azimuth", 0.5f}, {"length", 2.0f}, {"width", 0.25f}, {"lift", 0.125f}, {"droop", 0.75f}, {"slot", 1}}},
        {"wind_branch",  {{"root", {1.0f, 2.0f, 3.0f}}, {"tip", {4.0f, 5.0f, 6.0f}}, {"phase", 0.5f}, {"flexibility", 0.25f}, {"weight", 0.75f}, {"weights", "one"}}},
        {"leaf_coordinate", {{"attachment", {1.0f, 2.0f, 3.0f}}, {"inner", 0.5f}, {"flutter", 0.25f}, {"measure", "height"}}},
        {"formulas",     {{"inputs", {{{"name", "a"}, {"value", 0.5f}}, {{"name", "b"}, {"value", 1.0f}}}}, {"rows", {"x = a", "int  n = b*2", "vec3 p = x; 0; n"}}}},
        {"extrusion",    {{"axis", "x"}, {"front", 1.0f}, {"back", -2.0f}, {"end", "point"}, {"point", {0.5f, 0.25f}}, {"piece_count", 3}, {"map", "along"}, {"map_space", "piece"},
                          {"pieces", {{0, 1, 2}, {0, 2, 3}}}, {"slot", 1}, {"front_slot", 2}, {"back_slot", -1}}},
        {"region_rectangle", {{"size_x", 2.0f}, {"size_y", 3.0f}, {"corner_radius", 0.25f}, {"chord_error", 0.5f}, {"edge_name", "rim"}}},
        {"region_circle",    {{"radius", 2.0f}, {"chord_error", 0.5f}, {"edge_name", "rim"}}},
        {"region_ellipse",   {{"radius_x", 2.0f}, {"radius_y", 3.0f}, {"chord_error", 0.5f}, {"edge_name", "rim"}}},
        {"region_slot",      {{"length", 2.0f}, {"width", 1.5f}, {"chord_error", 0.5f}, {"edge_name", "rim"}}},
        {"region_polygon",   {{"sides", 7}, {"circumradius", 2.0f}, {"corner_radius", 0.25f}, {"chord_error", 0.5f}, {"edge_name", "rim"}}},
        {"region_from_profile", {{"edge_name", "rim"}}},
        {"region_boolean",   {{"operation", "xor"}}},
        {"region_offset",    {{"delta", -0.5f}, {"miter_limit", 2.0f}, {"chord_error", 0.5f}, {"join", "bevel"}}},
        {"region_fillet",    {{"radius", 0.5f}, {"least_turn", 30.0f}, {"chord_error", 0.5f}, {"mode", "chamfer"}, {"corners", "concave"}}},
        {"region_transform", {{"x", 1.0f}, {"y", 2.0f}, {"rotation", 30.0f}, {"scale_x", 2.0f}, {"scale_y", 0.5f}, {"mirror", "y"}}},
        {"region_simplify",  {{"tolerance", 0.5f}}},
        {"tag_faces",        {{"tag", "left wall"}}},
        {"bevel_edges",      {{"width", 0.25f}, {"segments", 3}, {"profile", 0.75f}, {"width_type", "width"}, {"loop_slide", true}, {"corner", "round"}, {"spread", 0.5f}}},
        {"inset_faces",      {{"thickness", 0.25f}, {"depth", -0.5f}, {"mode", "individual"}, {"even_offset", false}, {"relative_offset", true}, {"boundary", false}, {"edge_rail", true}, {"outset", true}}},
        {"delete_faces",     nlohmann::json::object()},
        {"extrude_faces",    {{"distance", -0.25f}, {"mode", "vector"}, {"direction", {1.0f, 2.0f, 3.0f}}, {"cut", true}}},
        {"set_material",     {{"slot", 3}}},
        {"set_crease",       {{"sharpness", 2.5f}}},
        {"shell",            {{"thickness", 0.25f}, {"side", "both"}, {"miter_limit", 2.0f}}},
        {"mirror",           {{"point", {1.0f, 2.0f, 3.0f}}, {"normal", {0.0f, 1.0f, 0.0f}}, {"keep_original", false}, {"weld_distance", 0.5f}}},
        {"bend",             {{"axis", "z"}, {"toward", "y"}, {"center", {1.0f, 2.0f, 3.0f}}, {"limits_from_bounds", false}, {"low", -1.0f}, {"high", 2.0f}, {"cuts", 3}, {"angle", 45.0f}}},
        {"twist",            {{"axis", "x"}, {"center", {1.0f, 2.0f, 3.0f}}, {"limits_from_bounds", false}, {"low", -1.0f}, {"high", 2.0f}, {"cuts", 3}, {"angle", 45.0f}}},
        {"taper",            {{"axis", "z"}, {"center", {1.0f, 2.0f, 3.0f}}, {"limits_from_bounds", true}, {"low", 0.0f}, {"high", 1.0f}, {"cuts", 0}, {"scale_a", 2.0f}, {"scale_b", 0.25f}}},
        {"decimate",         {{"target", "error"}, {"ratio", 0.25f}, {"error", 0.5f}, {"lock_borders", true}}},
        {"select_tag",       {{"tag", "left wall"}}},
        {"select_normal",    {{"direction", {1.0f, 2.0f, 3.0f}}, {"tolerance", 5.0f}}},
        {"select_slope",     {{"up", {1.0f, 2.0f, 3.0f}}, {"least", 5.0f}, {"most", 25.0f}}},
        {"select_sharp",     {{"angle", 45.0f}, {"bend", "concave"}}},
        {"select_boundary",  nlohmann::json::object()},
        {"select_all",       nlohmann::json::object()},
        {"select_outline",   nlohmann::json::object()},
        {"select_between",   nlohmann::json::object()},
        {"select_combine",   {{"operation", "without"}}},
        {"switch_selection", {{"index", 2}}},
        {"switch_region",    {{"index", 2}}},
        {"extrude_region",   {{"front", 1.0f}, {"back", -2.0f}, {"taper", 0.25f}, {"axis", "y"}, {"front_end", "open"}, {"back_end", "open"}, {"map", "along"}, {"map_space", "piece"},
                              {"slot", 1}, {"front_slot", 2}, {"back_slot", 3}, {"hole_slot", 4}}},
        {"region_to_sdf2d",  nlohmann::json::object()},
        {"detail",       {{"own", 5}, {"least", 4}, {"most", 10}, {"dimensions", 2}, {"step", 2}}},
        {"check",        {{"order", 3}, {"kind", "walkability"}, {"failure", "greater"}, {"a", 0.5f}, {"b", 1.0f}, {"c", 0.0f}, {"d", 2.0f}, {"message", "{a} m over {b} m"}}},
        {"light_frame",  {{"order", 2}, {"name", "lamp"}, {"type", "spot"}, {"position", {1.0f, 2.0f, 3.0f}}, {"direction", {1.0f, 0.0f, 0.0f}}, {"color", {1.0f, 0.5f, 0.25f}},
                          {"intensity", 12.0f}, {"range", 6.0f}, {"inner_spot_angle", 0.25f}, {"outer_spot_angle", 0.5f}}},
    };
    for (const auto& [type, parameters] : cases) {
        Test_graph     test;
        nlohmann::json written = nlohmann::json::object();
        test.add(type, parameters).write_parameters(written);
        EXPECT_EQ(written, parameters) << type;
    }
}

TEST(Geometry_graph_nodes, an_int_output_feeds_a_float_input)
{
    Test_graph           test;
    Geometry_graph_node& count = test.add("integer", {{"value", -3}});
    Geometry_graph_node& math  = test.add("math",    {{"operation", static_cast<int>(Math_node::Math_operation::multiply)}, {"b", 0.5f}});
    test.connect(count, math, 0);
    test.graph.evaluate();
    EXPECT_EQ(count.get_output(0), (editor::Geometry_payload{.value = -3}));    // the output keeps its type
    EXPECT_EQ(math .get_input (0), (editor::Geometry_payload{.value = -3.0f})); // converted where it is read
    EXPECT_EQ(math .get_output(0).get_float(), -1.5f);
}

TEST(Geometry_graph_nodes, a_bool_output_feeds_an_int_input)
{
    for (const float a : {0.0f, 2.0f}) {
        Test_graph           test;
        Geometry_graph_node& limit  = test.add("compare", {{"operation", static_cast<int>(editor::Compare_node::Compare_operation::greater)}, {"a", a}, {"b", 1.0f}});
        Geometry_graph_node& low    = test.add("float",   {{"value", 10.0f}});
        Geometry_graph_node& high   = test.add("float",   {{"value", 20.0f}});
        Geometry_graph_node& choice = test.add("switch_float");
        test.connect(limit, choice, 0);
        test.connect(low,   choice, 1);
        test.connect(high,  choice, 2);
        test.graph.evaluate();
        EXPECT_EQ(choice.get_input (0), (editor::Geometry_payload{.value = (a > 1.0f) ? 1 : 0}));
        EXPECT_EQ(choice.get_output(0).get_float(), (a > 1.0f) ? 20.0f : 10.0f);
    }
}

// (-1) ^ 0.5 as a radius: the node that cannot take the mesh tells why, and the rest of the run goes on.
TEST(Geometry_graph_nodes, a_mesh_that_is_not_finite_is_a_problem_of_the_node)
{
    Test_graph           test;
    Geometry_graph_node& radius  = test.add("math", {{"operation", static_cast<int>(Math_node::Math_operation::power)}, {"a", -1.0f}, {"b", 0.5f}});
    Geometry_graph_node& ball    = test.add("mesh_sphere");
    Geometry_graph_node& box     = test.add("mesh_box");
    Geometry_graph_node& repair  = test.add("repair");
    Geometry_graph_node& boolean = test.add("mesh_boolean");
    Geometry_graph_node& after   = test.add("passthrough");
    test.connect(radius, ball,    0);
    test.connect(ball,   repair,  0);
    test.connect(box,    boolean, 0);
    test.connect(ball,   boolean, 1);
    test.connect(box,    after,   0);
    test.graph.evaluate();
    const auto is_told = [](const Geometry_graph_node& node, const std::string& problem) {
        const std::vector<std::string> warnings = node.get_warnings();
        return node.get_evaluation_problem().starts_with(problem) && (std::ranges::find(warnings, node.get_evaluation_problem()) != warnings.end());
    };
    EXPECT_TRUE(is_told(repair,  "the mesh has a point that is not finite"))       << repair .get_evaluation_problem();
    EXPECT_TRUE(is_told(boolean, "the second mesh has a point that is not finite")) << boolean.get_evaluation_problem();
    EXPECT_EQ(repair .get_output(0).get_geometry(), nullptr);
    EXPECT_EQ(boolean.get_output(0).get_geometry(), nullptr);
    EXPECT_NE(after  .get_output(0).get_geometry(), nullptr);
    EXPECT_TRUE(ball.get_mesh_problem().starts_with("Not drawn: the mesh has a point that is not finite")) << ball.get_mesh_problem();
    for (const Geometry_graph_node* const node : {&repair, &boolean, &box, &after}) {
        EXPECT_EQ(node->get_mesh_problem(), "") << node->get_name();
    }

    radius.read_parameters({{"operation", static_cast<int>(Math_node::Math_operation::power)}, {"a", 1.0f}, {"b", 0.5f}});
    test.graph.evaluate();
    EXPECT_EQ(ball   .get_mesh_problem(), "");
    EXPECT_EQ(repair .get_evaluation_problem(), "");
    EXPECT_EQ(boolean.get_evaluation_problem(), "");
    EXPECT_NE(repair .get_output(0).get_geometry(), nullptr);
    EXPECT_NE(boolean.get_output(0).get_geometry(), nullptr);
}

TEST(Geometry_graph_nodes, other_types_do_not_link)
{
    using Key = editor::Geometry_pin_key;
    const Geometry_graph graph;
    for (std::size_t source = Key::geometry; source <= Key::sdf_function; ++source) {
        for (std::size_t sink = Key::geometry; sink <= Key::sdf_function; ++sink) {
            const bool is_converted = ((source == Key::int_value) && (sink == Key::float_value)) || ((source == Key::bool_value) && (sink == Key::int_value));
            EXPECT_EQ(graph.are_keys_compatible(source, sink), (source == sink) || is_converted) << source << " -> " << sink;
        }
    }
    Test_graph           test;
    Geometry_graph_node& number = test.add("float");
    Geometry_graph_node& choice = test.add("switch_int");
    EXPECT_EQ(test.graph.connect(&number.get_output_pins()[0], &choice.get_input_pins()[0]), nullptr);
}

TEST(Geometry_graph_nodes, a_group_pin_converts_on_either_side)
{
    // A bool feeds the group's int input, which feeds a float; the int feeds a float output.
    editor::test::Group_builder builder;
    const std::size_t input = builder.add_node("group_input", {{"name", "count"}, {"type", "int"}, {"order", 0}, {"default", 4}});
    const std::size_t half  = builder.add_node("math", {{"operation", static_cast<int>(Math_node::Math_operation::multiply)}, {"b", 0.5f}});
    builder.add_link(input, half, 0);
    static_cast<void>(builder.add_output("half",  "float", half));
    static_cast<void>(builder.add_output("count", "float", input));
    editor::test::Group_instance instance{builder.make("convert")};
    instance.evaluate();
    EXPECT_EQ(instance.get_result().numbers, (std::vector<float>{2.0f, 4.0f})); // the default of the pin

    Geometry_graph                             graph;
    const std::shared_ptr<Geometry_graph_node> flag = editor::make_geometry_graph_node(editor::test::get_empty_context(), "bool");
    flag->read_parameters({{"value", true}});
    graph.register_node(flag.get());
    graph.register_node(&instance.get_node());
    ASSERT_NE(graph.connect(&flag->get_output_pins()[0], &instance.get_node().get_input_pins()[0]), nullptr);
    graph.evaluate();
    EXPECT_EQ(instance.get_result().numbers, (std::vector<float>{0.5f, 1.0f}));
    graph.unregister_node(&instance.get_node());
    graph.unregister_node(flag.get());
}
