#include "geometry_graph/geometry_graph.hpp"
#include "geometry_graph/geometry_graph_node.hpp"
#include "geometry_graph/geometry_graph_node_factory.hpp"
#include "geometry_graph/geometry_group_file.hpp"
#include "geometry_graph/geometry_node_grouping.hpp"
#include "geometry_graph/nodes/group_nodes.hpp"
#include "geometry_graph/test/group_instance.hpp"
#include "graph_editor/embedded_group.hpp"
#include "level/kit_part_list.hpp"

#include "erhe_geometry/geometry.hpp"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <thread>

namespace {

using namespace editor;
using editor::test::get_empty_context;
using editor::test::Group_builder;
using editor::test::Group_instance;
using json = nlohmann::json;

[[nodiscard]] auto make_formula_parameters(const std::vector<std::string>& inputs, const std::vector<std::string>& rows) -> json
{
    json input_list = json::array();
    for (const std::string& name : inputs) {
        input_list.push_back(json{{"name", name}, {"value", 0.0f}});
    }
    return json{{"inputs", input_list}, {"rows", rows}};
}

// Boxes in a row along x that touch: from i to i + 1 shares of the length, as deep as z says.
class Row_group
{
public:
    explicit Row_group(const std::vector<std::string>& rows = {"low = length * i / 7", "high = length * (i + 1) / 7", "deep = 1"})
    {
        count    = builder.add_node("group_input", {{"name", "count"}, {"type", "int"}, {"order", 0}, {"default", 3}});
        length   = builder.add_node("group_input", {{"name", "length"}, {"type", "float"}, {"order", 1}, {"default", 7.0f}});
        index    = builder.add_node("for_each_index");
        formulas = builder.add_node("formulas", make_formula_parameters({"i", "length", "n"}, rows));
        box      = builder.add_node("box", {{"lo", {0.0f, 0.0f, 0.0f}}});
        builder.add_link(index,    formulas, 0);
        builder.add_link(length,   formulas, 1);
        builder.add_link(formulas, box,      1, 0); // low x
        builder.add_link(formulas, box,      4, 1); // high x
        builder.add_link(formulas, box,      6, 2); // high z
        builder.add_output("part", "part", box);
    }

    void read_count() { builder.add_link(index, formulas, 2, 1); }

    Group_builder builder;
    std::size_t   count;
    std::size_t   length;
    std::size_t   index;
    std::size_t   formulas;
    std::size_t   box;
};

void set_for_each(Group_node& node, const json& values = json::object())
{
    node.read_parameters(json{{"for_each", true}, {"values", values}});
    ASSERT_EQ(node.get_run(), Group_run::for_each_index);
}

// The low x of each part, in the order of the mesh.
[[nodiscard]] auto get_starts(const Geometry_payload& payload, const std::size_t axis = 0) -> std::vector<float>
{
    const std::shared_ptr<const Kit_part_list> part = payload.get_part();
    std::vector<float>                         starts;
    if (!part) {
        return starts;
    }
    const std::vector<float> positions = test::get_mesh_content(*make_part_geometry(*part, 30.0f)).positions;
    const std::size_t        size      = positions.size() / part->get_part_count();
    for (std::size_t first = 0; first < positions.size(); first += size) {
        float low = positions[first + axis];
        for (std::size_t i = 0; i < size; i += 3) {
            low = std::min(low, positions[first + i + axis]);
        }
        starts.push_back(low);
    }
    return starts;
}

} // anonymous namespace

TEST(Geometry_graph_for_each, the_parts_of_each_index_are_joined_in_order)
{
    Group_instance instance{Row_group{}.builder.make("row")};
    Group_node&    node = instance.get_node();
    instance.evaluate(); // once: index 0 of 1
    EXPECT_EQ(get_starts(node.get_output(0)), (std::vector<float>{0.0f}));
    set_for_each(node);
    instance.evaluate(); // the count is the default of the group
    EXPECT_EQ(get_starts(node.get_output(0)), (std::vector<float>{0.0f, 1.0f, 2.0f}));
    set_for_each(node, {{"count", 0}});
    instance.evaluate();
    EXPECT_FALSE(node.get_output(0).has_value());
    EXPECT_EQ(node.get_evaluation_problem(), "");
    set_for_each(node, {{"count", 5}, {"length", 14.0f}});
    instance.evaluate();
    EXPECT_EQ(get_starts(node.get_output(0)), (std::vector<float>{0.0f, 2.0f, 4.0f, 6.0f, 8.0f}));
    for (const int count : {-1, 1001}) {
        set_for_each(node, {{"count", count}});
        instance.evaluate();
        EXPECT_FALSE(node.get_output(0).has_value());
        EXPECT_EQ(node.get_evaluation_problem(), "the count is " + std::to_string(count) + "; it is from 0 to 1000");
    }
    node.read_parameters(json{{"for_each", false}});
    instance.evaluate();
    EXPECT_EQ(node.get_evaluation_problem(), "");
    EXPECT_EQ(get_starts(node.get_output(0)), (std::vector<float>{0.0f}));
}

TEST(Geometry_graph_for_each, an_unchanged_index_does_not_run_again)
{
    const auto count_runs = [](Group_instance& instance, const std::size_t node, const json& values) -> std::uint64_t {
        const std::uint64_t before = instance.get_revisions()[node];
        set_for_each(instance.get_node(), values);
        instance.evaluate();
        return instance.get_revisions()[node] - before;
    };
    Row_group row;
    {
        Group_instance instance{row.builder.make("row")};
        EXPECT_EQ(count_runs(instance, row.formulas, {{"count", 4}}), 4u);
        EXPECT_EQ(count_runs(instance, row.formulas, {{"count", 4}}), 0u);
        EXPECT_EQ(count_runs(instance, row.formulas, {{"count", 6}}), 2u);
        EXPECT_EQ(get_starts(instance.get_node().get_output(0)), (std::vector<float>{0.0f, 1.0f, 2.0f, 3.0f, 4.0f, 5.0f}));
        EXPECT_EQ(count_runs(instance, row.formulas, {{"count", 2}}), 0u);
        EXPECT_EQ(get_starts(instance.get_node().get_output(0)), (std::vector<float>{0.0f, 1.0f}));
        EXPECT_FALSE(instance.get_node().is_subgraph_evaluation_needed());
        EXPECT_EQ(count_runs(instance, row.formulas, {{"count", 3}, {"length", 14.0f}}), 3u);
        EXPECT_EQ(get_starts(instance.get_node().get_output(0)), (std::vector<float>{0.0f, 2.0f, 4.0f}));
    }
    // With the count read, every index depends on it.
    row = Row_group{{"low = length * i / n", "high = length * (i + 1) / n", "deep = 1"}};
    row.read_count();
    Group_instance instance{row.builder.make("row")};
    EXPECT_EQ(count_runs(instance, row.formulas, {{"count", 1}}), 1u);
    EXPECT_EQ(count_runs(instance, row.formulas, {{"count", 7}}), 7u);
    EXPECT_EQ(get_starts(instance.get_node().get_output(0)).back(), 6.0f);
    EXPECT_EQ(count_runs(instance, row.formulas, {{"count", 2}}), 2u);
    EXPECT_EQ(get_starts(instance.get_node().get_output(0)), (std::vector<float>{0.0f, 3.5f}));
}

TEST(Geometry_graph_for_each, neighbours_share_the_points_of_one_formula)
{
    Group_instance instance{Row_group{}.builder.make("row")};
    set_for_each(instance.get_node(), {{"count", 200}, {"length", 0.7234f}});
    instance.evaluate();
    const std::vector<float> positions = test::get_mesh_content(*make_part_geometry(*instance.get_node().get_output(0).get_part(), 30.0f)).positions;
    const std::size_t        size      = positions.size() / 200;
    const auto               get_end   = [&](const std::size_t part, const bool is_high) {
        float x = positions[part * size];
        for (std::size_t i = 0; i < size; i += 3) {
            x = is_high ? std::max(x, positions[(part * size) + i]) : std::min(x, positions[(part * size) + i]);
        }
        return x;
    };
    for (std::size_t part = 0; part < 199; ++part) {
        EXPECT_EQ(get_end(part, true), get_end(part + 1, false)) << part; // to the bit
    }
}

TEST(Geometry_graph_for_each, a_grid_is_one_in_another)
{
    const std::shared_ptr<const Embedded_group> row = Row_group{{"low = i", "high = i + 0.5", "deep = length"}}.builder.make("row");
    Group_builder                               builder;
    const std::size_t count   = builder.add_node("group_input", {{"name", "count"}, {"type", "int"}, {"order", 0}, {"default", 2}});
    const std::size_t across  = builder.add_node("group_input", {{"name", "across"}, {"type", "int"}, {"order", 1}, {"default", 3}});
    const std::size_t index   = builder.add_node("for_each_index");
    const std::size_t formula = builder.add_node("formulas", make_formula_parameters({"i", "across"}, {"deep = i + 1", "int n = across + i", "vec3 at = 0; 10 * i; 0"}));
    const std::size_t inner   = builder.add_node("row", {{"for_each", true}});
    const std::size_t frame   = builder.add_node("frame");
    const std::size_t move    = builder.add_node("transform_part");
    builder.add_link(index,   formula, 0);
    builder.add_link(across,  formula, 1);
    builder.add_link(formula, inner,   0, 1);
    builder.add_link(formula, inner,   1, 0);
    builder.add_link(formula, frame,   0, 2);
    builder.add_output("part", "part", move);
    static_cast<void>(count);

    Group_instance probe{builder.make("grid", {row})};
    // The slots of the transform are those of the general node.
    const Geometry_graph_node& transform = *probe.get_inner_nodes()[move];
    for (const erhe::graph::Pin& pin : transform.get_input_pins()) {
        if (pin.get_key() == Geometry_pin_key::part)       { builder.add_link(inner, move, pin.get_slot()); }
        if (pin.get_key() == Geometry_pin_key::mat4_value) { builder.add_link(frame, move, pin.get_slot()); }
    }
    Group_instance instance{builder.make("grid", {row})};
    set_for_each(instance.get_node());
    instance.evaluate();
    const Geometry_payload& output = instance.get_node().get_output(0);
    EXPECT_EQ(get_starts(output, 0), (std::vector<float>{0.0f, 1.0f, 2.0f, 0.0f, 1.0f, 2.0f, 3.0f}));
    EXPECT_EQ(get_starts(output, 1), (std::vector<float>{0.0f, 0.0f, 0.0f, 10.0f, 10.0f, 10.0f, 10.0f}));
}

TEST(Geometry_graph_for_each, a_run_that_fails_names_the_index)
{
    Row_group                                   row{{"low = i", "high = i + 1 / (3 - i)", "deep = 1"}};
    const std::shared_ptr<const Embedded_group> definition = row.builder.make("row");
    Group_instance                              instance{definition};
    set_for_each(instance.get_node(), {{"count", 5}});
    instance.evaluate();
    EXPECT_FALSE(instance.get_node().get_output(0).has_value());
    EXPECT_EQ(instance.get_node().get_evaluation_problem(), "at index 3, the node 'Formulas': the row 'high' is inf");
    ASSERT_EQ(instance.get_node().get_warnings().size(), 1u);
    set_for_each(instance.get_node(), {{"count", 6}}); // the same index fails again
    instance.evaluate();
    EXPECT_EQ(instance.get_node().get_evaluation_problem(), "at index 3, the node 'Formulas': the row 'high' is inf");
    set_for_each(instance.get_node(), {{"count", 3}});
    instance.evaluate();
    EXPECT_EQ(instance.get_node().get_evaluation_problem(), "");
    EXPECT_EQ(get_starts(instance.get_node().get_output(0)).size(), 3u);

    // One inside another names both.
    Group_builder     outer;
    const std::size_t count = outer.add_node("group_input", {{"name", "count"}, {"type", "int"}, {"order", 0}, {"default", 2}});
    const std::size_t index = outer.add_node("for_each_index");
    const std::size_t n     = outer.add_node("formulas", make_formula_parameters({"i"}, {"int n = 3 + i"}));
    const std::size_t inner = outer.add_node("row", {{"for_each", true}});
    outer.add_link(index, n,     0);
    outer.add_link(n,     inner, 0);
    outer.add_output("part", "part", inner);
    static_cast<void>(count);
    Group_instance nested{outer.make("outer", {definition})};
    set_for_each(nested.get_node());
    nested.evaluate();
    EXPECT_EQ(nested.get_node().get_evaluation_problem(), "at index 1, the node 'For Each Part': at index 3, the node 'Formulas': the row 'high' is inf");

    // A part that is refused goes on, as it may be one that is not used.
    Row_group      flat{{"low = i", "high = i + 1 - step(2, i)", "deep = 1"}};
    Group_instance refused{flat.builder.make("flat")};
    set_for_each(refused.get_node(), {{"count", 4}});
    refused.evaluate();
    const std::shared_ptr<const Kit_part_list> part = refused.get_node().get_output(0).get_part();
    ASSERT_TRUE(part && (part->get_refusal() != nullptr));
    EXPECT_TRUE(part->get_refusal()->starts_with("at index 2: ")) << *part->get_refusal();
}

TEST(Geometry_graph_for_each, a_group_needs_a_count_and_gives_parts)
{
    Row_group     row;
    Group_builder no_count;
    no_count.add_output("part", "part", no_count.add_node("box"));
    Group_builder number = row.builder;
    number.add_output("low", "float", row.formulas);
    for (const auto& [builder, message] : std::initializer_list<std::pair<const Group_builder*, const char*>>{{&no_count, "needs an int input 'count'"}, {&number, "of the type part alone"}}) {
        Group_instance instance{builder->make("test")};
        EXPECT_NE(instance.get_node().refuse_parameters({{"for_each", true}}).find(message), std::string::npos);
        instance.get_node().read_parameters({{"for_each", true}}); // as when its definition loses the input
        instance.evaluate();
        EXPECT_NE(instance.get_node().get_evaluation_problem().find(message), std::string::npos) << instance.get_node().get_evaluation_problem();
    }
    Group_instance instance{row.builder.make("test")};
    EXPECT_EQ(instance.get_node().refuse_parameters({{"for_each", true}}), "");
    EXPECT_NE(instance.get_node().refuse_parameters({{"for_each", 1}}), "");
}

TEST(Geometry_graph_for_each, the_parameters_tell_how_a_group_runs)
{
    const std::shared_ptr<Geometry_graph_node> node = make_geometry_graph_node(get_empty_context(), "for_each_part");
    json written = json::object();
    node->write_parameters(written);
    EXPECT_EQ(written["for_each"], true);
    EXPECT_EQ(node->get_name(), "For Each Part");
    EXPECT_EQ(node->get_input_pins()[0].get_name(), "count");

    Group_instance instance{Row_group{}.builder.make("row")};
    Group_node&    group = instance.get_node();
    json once = json::object();
    group.write_parameters(once);
    EXPECT_FALSE(once.contains("for_each"));
    set_for_each(group);
    json each = json::object();
    group.write_parameters(each);
    group.read_parameters(once); // an undo
    EXPECT_EQ(group.get_run(), Group_run::once);
    group.read_parameters(each);
    EXPECT_EQ(group.get_run(), Group_run::for_each_index);
    EXPECT_EQ(group.get_factory_type_name(), "row");

    // The pins of formulas and of a group with a run per index are named in a file.
    const json asset = Row_group{}.builder.make("row")->asset;
    const json named = json::parse(make_geometry_group_file_text(get_empty_context(), asset));
    EXPECT_EQ(named["links"][2]["source_pin"], "low");
    EXPECT_EQ(named["links"][1]["sink_pin"], "length");
    Geometry_group_file file;
    EXPECT_EQ(parse_geometry_group_file(get_empty_context(), "row", named.dump(), file), "");
    EXPECT_EQ(file.root["links"], asset["links"]);
}

TEST(Geometry_graph_for_each, grouping_leaves_the_index_and_ungroup_is_refused)
{
    Group_instance                                          instance{Row_group{}.builder.make("row")};
    const std::vector<std::shared_ptr<Geometry_graph_node>> nodes = instance.get_inner_nodes();
    Geometry_graph&                                         graph = instance.get_node().get_subgraph().graph;
    const Geometry_grouping_level level{.nodes = nodes, .graph = graph, .groups = {}, .find_place = [](const Geometry_graph_node&) { return std::nullopt; }};
    Geometry_node_replacement     replacement;
    EXPECT_EQ(plan_group_selected(get_empty_context(), level, nodes, "Inner", replacement), "");
    const auto is_index = [](const std::shared_ptr<Geometry_graph_node>& node) { return node->get_factory_type_name() == "for_each_index"; };
    EXPECT_TRUE (std::ranges::any_of(replacement.left_out, is_index));
    EXPECT_FALSE(std::ranges::any_of(replacement.removed,  is_index));

    const std::shared_ptr<Group_node> group = std::make_shared<Group_node>(get_empty_context());
    group->set_embedded_group(Row_group{}.builder.make("row"));
    set_for_each(*group);
    Geometry_graph                                          outer;
    const std::vector<std::shared_ptr<Geometry_graph_node>> outer_nodes{group};
    outer.register_node(group.get());
    const Geometry_grouping_level outer_level{.nodes = outer_nodes, .graph = outer, .groups = {}, .find_place = [](const Geometry_graph_node&) { return std::nullopt; }};
    EXPECT_NE(plan_ungroup(get_empty_context(), outer_level, group, replacement).find("runs once per index"), std::string::npos);
    outer.unregister_node(group.get());
}

TEST(Geometry_graph_for_each, instances_run_on_threads_at_once)
{
    const std::shared_ptr<const Embedded_group>    definition = Row_group{}.builder.make("row");
    constexpr std::size_t                          thread_count = 4;
    std::vector<std::unique_ptr<Group_instance>>   instances;
    std::array<std::size_t, thread_count>          difference_counts{};
    std::vector<std::thread>                       threads;
    for (std::size_t t = 0; t < thread_count; ++t) {
        set_for_each(instances.emplace_back(std::make_unique<Group_instance>(definition))->get_node());
    }
    for (std::size_t t = 0; t < thread_count; ++t) {
        threads.emplace_back([&, t]() {
            for (std::size_t i = 0; i < 200; ++i) {
                const std::size_t count  = (i + t) % 9;
                const float       length = 7.0f * static_cast<float>(1 + ((i * (t + 1)) % 5));
                instances[t]->get_node().read_parameters({{"values", {{"count", count}, {"length", length}}}});
                instances[t]->evaluate();
                const std::vector<float> starts = get_starts(instances[t]->get_node().get_output(0));
                bool is_equal = starts.size() == count;
                for (std::size_t k = 0; is_equal && (k < count); ++k) {
                    is_equal = starts[k] == ((length / 7.0f) * static_cast<float>(k));
                }
                difference_counts[t] += is_equal ? 0 : 1;
            }
        });
    }
    for (std::thread& thread : threads) {
        thread.join();
    }
    EXPECT_EQ(difference_counts, (std::array<std::size_t, thread_count>{}));
}
