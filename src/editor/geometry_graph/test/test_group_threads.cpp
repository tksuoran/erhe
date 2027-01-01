#include "geometry_graph/test/group_instance.hpp"

#include "geometry_graph/nodes/group_nodes.hpp"
#include "graph_editor/embedded_group.hpp"

#include <gtest/gtest.h>

#include <array>
#include <functional>
#include <memory>
#include <thread>

namespace {

using editor::Embedded_group;
using editor::test::Group_instance;
using editor::test::Mesh_comparison;
using editor::test::Result;
using editor::test::Values;

constexpr std::size_t thread_count = 2;

// The sets differ in one input or in all, so a run reaches a part of the graph or the whole of it.
[[nodiscard]] auto make_value_sets(const std::vector<std::string>& inputs) -> std::vector<Values>
{
    std::vector<Values> sets;
    Values              values;
    for (std::size_t i = 0; i < inputs.size(); ++i) {
        values[inputs[i]] = 0.5f + (0.25f * static_cast<float>(i));
    }
    sets.push_back(values);
    for (const std::string& input : inputs) {
        values[input] += 0.375f;
        sets.push_back(values);
    }
    return sets;
}

[[nodiscard]] auto evaluate_sets(const std::shared_ptr<const Embedded_group>& definition, const std::vector<Values>& sets, const Mesh_comparison comparison = Mesh_comparison::exact) -> std::vector<Result>
{
    Group_instance      instance{definition};
    std::vector<Result> results;
    for (const Values& values : sets) {
        instance.set_values(values);
        instance.evaluate();
        results.push_back(instance.get_result(comparison));
    }
    return results;
}

void run_threads(const std::function<void(std::size_t thread_index)>& body)
{
    std::array<std::thread, thread_count> threads;
    for (std::size_t i = 0; i < thread_count; ++i) {
        threads[i] = std::thread{body, i};
    }
    for (std::thread& thread : threads) {
        thread.join();
    }
}

// Each thread starts at another set, so the two evaluate different values at a time.
[[nodiscard]] auto count_differences(
    Group_instance&            instance,
    const std::vector<Values>& sets,
    const std::vector<Result>& expected,
    const std::size_t          first_set,
    const std::size_t          iteration_count,
    const Mesh_comparison      comparison = Mesh_comparison::exact
) -> std::size_t
{
    std::size_t difference_count = 0;
    for (std::size_t i = 0; i < iteration_count; ++i) {
        const std::size_t set = (first_set + i) % sets.size();
        instance.set_values(sets[set]);
        instance.evaluate();
        if (!(instance.get_result(comparison) == expected[set])) {
            ++difference_count;
        }
    }
    return difference_count;
}

void check_two_instances(
    const std::shared_ptr<const Embedded_group>& definition,
    const std::vector<std::string>&              inputs,
    const std::size_t                            iteration_count,
    const Mesh_comparison                        comparison = Mesh_comparison::exact
)
{
    const std::vector<Values> sets     = make_value_sets(inputs);
    const std::vector<Result> expected = evaluate_sets(definition, sets, comparison);
    std::array<std::unique_ptr<Group_instance>, thread_count> instances;
    for (std::unique_ptr<Group_instance>& instance : instances) {
        instance = std::make_unique<Group_instance>(definition); // on the main thread; the first run is the other thread's
    }
    std::array<std::size_t, thread_count> difference_counts{};
    run_threads([&](const std::size_t thread_index) {
        difference_counts[thread_index] = count_differences(*instances[thread_index], sets, expected, thread_index, iteration_count, comparison);
    });
    for (const std::size_t difference_count : difference_counts) {
        EXPECT_EQ(difference_count, 0u);
    }
}

// Building and destroying included.
void check_build_on_threads(const std::shared_ptr<const Embedded_group>& definition, const std::vector<std::string>& inputs, const std::size_t build_count)
{
    const std::vector<Values> sets     = make_value_sets(inputs);
    const std::vector<Result> expected = evaluate_sets(definition, sets);
    std::array<std::size_t, thread_count> difference_counts{};
    run_threads([&](const std::size_t thread_index) {
        for (std::size_t i = 0; i < build_count; ++i) {
            Group_instance instance{definition};
            difference_counts[thread_index] += count_differences(instance, sets, expected, thread_index + i, sets.size());
        }
    });
    for (const std::size_t difference_count : difference_counts) {
        EXPECT_EQ(difference_count, 0u);
    }
}

} // anonymous namespace

TEST(Detached_group_threads, two_math_instances)
{
    check_two_instances(editor::test::make_math_definition(), {"a", "b", "c", "d"}, 5000);
}

TEST(Detached_group_threads, two_geometry_instances)
{
    check_two_instances(editor::test::make_geometry_definition(), {"width", "height", "depth", "post"}, 200);
}

TEST(Detached_group_threads, two_operator_instances)
{
    check_two_instances(editor::test::make_operator_definition(), {"size", "offset"}, 20);
}

TEST(Detached_group_threads, two_general_instances)
{
    check_two_instances(editor::test::make_general_definition(), {"size", "offset"}, 500);
}

TEST(Detached_group_threads, two_part_instances)
{
    check_two_instances(editor::test::make_part_definition(), {"width", "height", "depth", "lean"}, 300);
}

TEST(Detached_group_threads, two_region_instances)
{
    check_two_instances(editor::test::make_region_definition(), {"size", "offset"}, 30);
}

TEST(Detached_group_threads, two_boolean_instances)
{
    check_two_instances(editor::test::make_boolean_definition(), {"size", "offset"}, 50);
}

TEST(Detached_group_threads, two_repair_instances)
{
    check_two_instances(editor::test::make_repair_definition(), {"size"}, 50, Mesh_comparison::facets);
}

TEST(Detached_group_threads, an_instance_moves_between_threads)
{
    const std::shared_ptr<const Embedded_group> definition = editor::test::make_geometry_definition();
    const std::vector<Values>                   sets       = make_value_sets({"width", "height", "depth", "post"});
    const std::vector<Result>                   expected   = evaluate_sets(definition, sets);
    Group_instance                              instance{definition};
    std::size_t                                 difference_count = 0;
    for (std::size_t i = 0; i < 4; ++i) {
        std::thread thread{[&]() { difference_count += count_differences(instance, sets, expected, i, sets.size()); }};
        thread.join();
        difference_count += count_differences(instance, sets, expected, i + 1, sets.size());
    }
    EXPECT_EQ(difference_count, 0u);
}

TEST(Detached_group_threads, build_and_destroy_math_off_the_main_thread)
{
    check_build_on_threads(editor::test::make_math_definition(), {"a", "b", "c", "d"}, 100);
}

TEST(Detached_group_threads, build_and_destroy_operators_off_the_main_thread)
{
    check_build_on_threads(editor::test::make_operator_definition(), {"size", "offset"}, 4);
}

TEST(Detached_group_threads, build_and_destroy_general_off_the_main_thread)
{
    check_build_on_threads(editor::test::make_general_definition(), {"size", "offset"}, 20);
}
