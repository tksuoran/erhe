#include "geometry_graph/test/group_instance.hpp"

#include "geometry_graph/geometry_graph_node.hpp"
#include "geometry_graph/graph_mesh.hpp"
#include "geometry_graph/nodes/group_nodes.hpp"
#include "graph_editor/embedded_group.hpp"

#include "erhe_geometry/geometry.hpp"

#include <gtest/gtest.h>

namespace {

using editor::Embedded_group;
using editor::test::Group_instance;
using editor::test::Values;

[[nodiscard]] auto find_changed(const std::vector<std::uint64_t>& before, const std::vector<std::uint64_t>& after) -> std::vector<std::size_t>
{
    std::vector<std::size_t> changed;
    for (std::size_t i = 0, end = after.size(); i < end; ++i) {
        if (before[i] != after[i]) {
            changed.push_back(i);
        }
    }
    return changed;
}

// What an instance that never ran before gives for those values.
[[nodiscard]] auto evaluate_new_instance(const std::shared_ptr<const Embedded_group>& definition, const Values& values) -> editor::test::Result
{
    Group_instance instance{definition};
    instance.set_values(values);
    instance.evaluate();
    return instance.get_result();
}

void check_incremental_evaluation(const std::shared_ptr<const Embedded_group>& definition, const Values& first_values, const std::vector<std::string>& inputs)
{
    Group_instance instance{definition};
    EXPECT_FALSE(instance.get_node().get_owning_graph_mesh());
    Values values = first_values;
    instance.set_values(values);
    instance.evaluate();
    EXPECT_EQ(instance.get_result(), evaluate_new_instance(definition, values));

    std::vector<std::uint64_t> revisions = instance.get_revisions();
    instance.set_values(values);
    instance.evaluate();
    EXPECT_TRUE(find_changed(revisions, instance.get_revisions()).empty()) << "equal values ran a node";

    for (const std::string& input : inputs) {
        const editor::test::Result before = instance.get_result();
        values[input] += 0.375f;
        instance.set_values(values);
        instance.evaluate();
        const std::vector<std::uint64_t> new_revisions = instance.get_revisions();
        EXPECT_EQ(find_changed(revisions, new_revisions), editor::test::find_dependents(*definition, input)) << input;
        EXPECT_FALSE(instance.get_result() == before) << input;
        EXPECT_EQ(instance.get_result(), evaluate_new_instance(definition, values)) << input;
        revisions = new_revisions;
    }
}

} // anonymous namespace

TEST(Detached_group_instance, math_values)
{
    Group_instance instance{editor::test::make_math_definition()};
    ASSERT_EQ(instance.get_inner_nodes().size(), 30u);
    instance.set_values({{"a", 1.0f}, {"b", 2.0f}, {"c", 3.0f}, {"d", 4.0f}});
    instance.evaluate();
    // Per input x with constant k: sum = x * k + x, branch = max(sum, k) * sum.
    const float ab = (1.5f * 1.5f) + (3.5f * 3.5f);
    const float cd = (6.0f * 6.0f) + (9.0f * 9.0f);
    const std::vector<float> numbers = instance.get_result().numbers;
    ASSERT_EQ(numbers.size(), 2u);
    EXPECT_FLOAT_EQ(numbers[0], ab + cd);
    EXPECT_FLOAT_EQ(numbers[1], ab * cd);
}

TEST(Detached_group_instance, math_runs_only_dependents)
{
    check_incremental_evaluation(editor::test::make_math_definition(), {{"a", 1.0f}, {"b", 2.0f}, {"c", 3.0f}, {"d", 4.0f}}, {"a", "b", "c", "d"});
}

TEST(Detached_group_instance, geometry_runs_only_dependents)
{
    const std::shared_ptr<const Embedded_group> definition = editor::test::make_geometry_definition();
    EXPECT_EQ(definition->asset["nodes"].size(), 30u);
    check_incremental_evaluation(definition, {{"width", 4.0f}, {"height", 3.0f}, {"depth", 0.25f}, {"post", 0.2f}}, {"width", "height", "depth", "post"});
}

TEST(Detached_group_instance, unset_value_is_the_default)
{
    const std::shared_ptr<const Embedded_group> definition = editor::test::make_geometry_definition();
    EXPECT_EQ(evaluate_new_instance(definition, {}), evaluate_new_instance(definition, {{"width", 4.0f}, {"height", 3.0f}, {"depth", 0.25f}, {"post", 0.2f}}));
}

// A caller that keeps a product may read it after the instance ran again: a run makes new geometries.
TEST(Detached_group_instance, a_run_leaves_the_product_before_it)
{
    Group_instance instance{editor::test::make_geometry_definition()};
    instance.evaluate();
    const std::shared_ptr<erhe::geometry::Geometry> product = instance.get_node().get_output(0).get_geometry();
    ASSERT_TRUE(product);
    const editor::test::Mesh_content content = editor::test::get_mesh_content(*product);
    instance.set_values({{"width", 9.0f}});
    instance.evaluate();
    EXPECT_NE(instance.get_node().get_output(0).get_geometry(), product);
    EXPECT_EQ(editor::test::get_mesh_content(*product), content);
}

TEST(Detached_group_instance, operators)
{
    const std::shared_ptr<const Embedded_group> definition = editor::test::make_operator_definition();
    check_incremental_evaluation(definition, {{"size", 1.0f}, {"offset", 0.5f}}, {"size", "offset"});
}
