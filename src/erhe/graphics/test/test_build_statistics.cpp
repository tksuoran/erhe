// Build_statistics_accumulator: summing and thread safety, without a Device.

#include "erhe_graphics/build_statistics.hpp"

#include <gtest/gtest.h>

#include <thread>
#include <vector>

using erhe::graphics::Build_kind;
using erhe::graphics::Build_statistics;
using erhe::graphics::Build_statistics_accumulator;
using erhe::graphics::Scoped_build_time;

TEST(Build_statistics, starts_at_zero)
{
    const Build_statistics_accumulator accumulator;
    const Build_statistics statistics = accumulator.get();
    EXPECT_EQ(statistics.spirv_compile  .count, 0u);
    EXPECT_EQ(statistics.spirv_cache_hit.count, 0u);
    EXPECT_EQ(statistics.shader_object  .count, 0u);
    EXPECT_EQ(statistics.render_pipeline.count, 0u);
    EXPECT_EQ(statistics.render_pipeline.get_ms(), 0.0);
}

TEST(Build_statistics, sums_each_kind_separately)
{
    Build_statistics_accumulator accumulator;
    accumulator.add(Build_kind::spirv_compile,   1, std::chrono::milliseconds{2});
    accumulator.add(Build_kind::spirv_compile,   1, std::chrono::milliseconds{3});
    accumulator.add(Build_kind::spirv_compile,   0, std::chrono::milliseconds{5}); // time only
    accumulator.add(Build_kind::spirv_cache_hit, 2, std::chrono::milliseconds{1});
    accumulator.add(Build_kind::shader_object,   3, std::chrono::milliseconds{4});
    accumulator.add(Build_kind::render_pipeline, 4, std::chrono::microseconds{500});
    accumulator.add(Build_kind::compute_pipeline, 5, std::chrono::milliseconds{6});

    const Build_statistics statistics = accumulator.get();
    EXPECT_EQ(statistics.spirv_compile  .count, 2u);
    EXPECT_DOUBLE_EQ(statistics.spirv_compile.get_ms(), 10.0);
    EXPECT_EQ(statistics.spirv_cache_hit.count, 2u);
    EXPECT_DOUBLE_EQ(statistics.spirv_cache_hit.get_ms(), 1.0);
    EXPECT_EQ(statistics.shader_object  .count, 3u);
    EXPECT_DOUBLE_EQ(statistics.shader_object.get_ms(), 4.0);
    EXPECT_EQ(statistics.render_pipeline.count, 4u);
    EXPECT_DOUBLE_EQ(statistics.render_pipeline.get_ms(), 0.5);
    EXPECT_EQ(statistics.compute_pipeline.count, 5u);
    EXPECT_DOUBLE_EQ(statistics.compute_pipeline.get_ms(), 6.0);
}

TEST(Build_statistics, scoped_time_adds_time_without_count)
{
    Build_statistics_accumulator accumulator;
    {
        const Scoped_build_time timer{accumulator, Build_kind::spirv_compile};
    }
    const Build_statistics statistics = accumulator.get();
    EXPECT_EQ(statistics.spirv_compile.count, 0u);
    EXPECT_GE(statistics.spirv_compile.time.count(), 0);
}

TEST(Build_statistics, adds_from_many_threads)
{
    Build_statistics_accumulator accumulator;
    constexpr int thread_count = 8;
    constexpr int add_count    = 1000;
    {
        std::vector<std::jthread> threads;
        for (int i = 0; i < thread_count; ++i) {
            threads.emplace_back([&accumulator]() {
                for (int j = 0; j < add_count; ++j) {
                    accumulator.add(Build_kind::render_pipeline, 1, std::chrono::nanoseconds{1});
                }
            });
        }
    }
    const Build_statistics statistics = accumulator.get();
    EXPECT_EQ(statistics.render_pipeline.count, static_cast<std::uint64_t>(thread_count * add_count));
    EXPECT_EQ(statistics.render_pipeline.time.count(), thread_count * add_count);
}
