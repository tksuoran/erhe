// The lowest peak of live bytes over every order of a graph's bake passes (doc/editor/graph_texture.md "Bake schedule").

#include "texture_graph/bake_schedule.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <limits>
#include <random>
#include <vector>

namespace editor::test {

namespace {

class Problem
{
public:
    std::vector<Bake_schedule_resource> resources;
    std::vector<Bake_schedule_pass>     passes;

    // A pass that writes one resource of the same index.
    void add(const std::size_t byte_count, std::vector<std::size_t> reads, const bool keep = false, const std::size_t scratch = 0)
    {
        resources.push_back(Bake_schedule_resource{.byte_count = byte_count, .keep = keep});
        passes.push_back(Bake_schedule_pass{.reads = std::move(reads), .writes = {resources.size() - 1}, .scratch_byte_count = scratch});
    }
};

// The peak of an order, or the maximum for one that reads what no pass has written.
[[nodiscard]] auto get_peak(const Problem& problem, const std::vector<std::size_t>& order) -> std::size_t
{
    std::vector<std::size_t> readers(problem.resources.size(), 0);
    std::vector<bool>        written(problem.resources.size(), false);
    for (const Bake_schedule_pass& pass : problem.passes) {
        for (const std::size_t r : pass.reads) {
            ++readers[r];
        }
    }
    std::size_t live = 0;
    std::size_t peak = 0;
    for (const std::size_t p : order) {
        const Bake_schedule_pass& pass = problem.passes[p];
        for (const std::size_t r : pass.reads) {
            if (!written[r]) {
                return std::numeric_limits<std::size_t>::max();
            }
        }
        for (const std::size_t r : pass.writes) {
            written[r] = true;
            live += problem.resources[r].byte_count;
        }
        peak = std::max(peak, live + pass.scratch_byte_count);
        for (const std::size_t r : pass.reads) {
            if ((--readers[r] == 0) && !problem.resources[r].keep) {
                live -= problem.resources[r].byte_count;
            }
        }
        for (const std::size_t r : pass.writes) {
            if ((readers[r] == 0) && !problem.resources[r].keep) {
                live -= problem.resources[r].byte_count;
            }
        }
    }
    return peak;
}

[[nodiscard]] auto find_lowest_peak(const Problem& problem) -> std::size_t
{
    std::vector<std::size_t> order(problem.passes.size());
    for (std::size_t i = 0; i < order.size(); ++i) {
        order[i] = i;
    }
    std::size_t lowest = std::numeric_limits<std::size_t>::max();
    do {
        lowest = std::min(lowest, get_peak(problem, order));
    } while (std::next_permutation(order.begin(), order.end()));
    return lowest;
}

} // anonymous namespace

TEST(Bake_schedule, a_chain_holds_two_targets)
{
    Problem problem;
    problem.add(4, {});
    for (std::size_t i = 0; i < 9; ++i) {
        problem.add(4, {i});
    }
    const Bake_schedule schedule = make_bake_schedule(problem.resources, problem.passes);
    EXPECT_EQ(schedule.peak_byte_count, 8u);
    EXPECT_EQ(schedule.lower_bound,     8u);
}

TEST(Bake_schedule, each_branch_ends_before_the_next_starts)
{
    // Three branches of a large target that a small one reads, joined at the end.
    Problem problem;
    for (std::size_t i = 0; i < 3; ++i) {
        problem.add(100, {});
        problem.add(1, {2 * i});
    }
    problem.add(1, {1, 3, 5}, true);
    const Bake_schedule schedule = make_bake_schedule(problem.resources, problem.passes);
    EXPECT_EQ(schedule.peak_byte_count, 103u);
    EXPECT_EQ(get_peak(problem, schedule.order), 103u);
}

TEST(Bake_schedule, matches_every_order_tried)
{
    std::mt19937 random{1234};
    for (int round = 0; round < 60; ++round) {
        Problem problem;
        const std::size_t pass_count = 4 + (random() % 4);
        for (std::size_t p = 0; p < pass_count; ++p) {
            std::vector<std::size_t> reads;
            for (std::size_t r = 0; r < p; ++r) {
                if ((random() % 3) == 0) {
                    reads.push_back(r);
                }
            }
            problem.add(1 + (random() % 16), std::move(reads), (random() % 5) == 0, random() % 6);
        }
        const Bake_schedule schedule = make_bake_schedule(problem.resources, problem.passes);
        ASSERT_EQ(schedule.order.size(), pass_count) << "round " << round;
        EXPECT_EQ(schedule.peak_byte_count, get_peak(problem, schedule.order)) << "round " << round;
        EXPECT_EQ(schedule.peak_byte_count, find_lowest_peak(problem)) << "round " << round;
        EXPECT_EQ(schedule.lower_bound, schedule.peak_byte_count) << "round " << round;
    }
}

TEST(Bake_schedule, a_search_cut_short_returns_a_valid_order)
{
    std::mt19937 random{99};
    Problem problem;
    for (std::size_t p = 0; p < 90; ++p) {
        std::vector<std::size_t> reads;
        for (std::size_t r = (p > 20) ? (p - 20) : 0; r < p; ++r) {
            if ((random() % 8) == 0) {
                reads.push_back(r);
            }
        }
        problem.add(1 + (random() % 64), std::move(reads));
    }
    const Bake_schedule schedule = make_bake_schedule(problem.resources, problem.passes, 50);
    ASSERT_EQ(schedule.order.size(), problem.passes.size());
    EXPECT_EQ(schedule.peak_byte_count, get_peak(problem, schedule.order));
    EXPECT_LE(schedule.lower_bound, schedule.peak_byte_count);
}

TEST(Bake_schedule, a_cycle_has_no_order)
{
    Problem problem;
    problem.add(1, {1});
    problem.add(1, {0});
    EXPECT_TRUE(make_bake_schedule(problem.resources, problem.passes).order.empty());
}

} // namespace editor::test
