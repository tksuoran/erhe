#include "sample_reader.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <cstddef>
#include <span>
#include <vector>

namespace power_deluxe::test {

TEST(Sample_reader, holds_each_sample_and_ends)
{
    const std::array<float, 3> samples{1.0f, -2.0f, 4.0f};
    Sample_reader reader{samples, 0, Sample_end::stop, 0.25};
    std::array<float, 20> values{};
    EXPECT_EQ(reader.read(values), 12u);
    for (std::size_t i = 0; i < 12; ++i) {
        EXPECT_EQ(values[i], samples[i / 4]);
    }
    EXPECT_EQ(reader.read(values), 0u);
}

TEST(Sample_reader, averages_what_passes_in_a_value)
{
    const std::array<float, 4> samples{1.0f, 2.0f, 3.0f, 5.0f};
    Sample_reader faster{samples, 0, Sample_end::stop, 2.0};
    std::array<float, 3> values{};
    EXPECT_EQ(faster.read(values), 2u);
    EXPECT_FLOAT_EQ(values[0], 1.5f);
    EXPECT_FLOAT_EQ(values[1], 4.0f);

    Sample_reader slower{samples, 0, Sample_end::stop, 0.75};
    EXPECT_EQ(slower.read(values), 3u);
    EXPECT_FLOAT_EQ(values[0], 1.0f);
    EXPECT_FLOAT_EQ(values[1], (0.25f * 1.0f + 0.5f * 2.0f) / 0.75f);
    EXPECT_FLOAT_EQ(values[2], (0.5f * 2.0f + 0.25f * 3.0f) / 0.75f);
}

TEST(Sample_reader, a_loop_has_the_exact_length_and_no_gap)
{
    // The first two samples are played once; a gap or a value of them in the loop would be seen
    const std::array<float, 7>  samples{-9.0f, -9.0f, 1.0f, 2.0f, 3.0f, 4.0f, 5.0f};
    const double                step = (3546895.0 / 2665.0) / 48000.0;
    Sample_reader               reader{samples, 2, Sample_end::loop, step};
    std::vector<float>          values(480000); // ten seconds, in blocks of another size than the loop
    for (std::size_t i = 0; i < values.size(); i += 480) {
        ASSERT_EQ(reader.read(std::span<float>{values}.subspan(i, 480)), 480u);
    }
    for (std::size_t i = 0; i < values.size(); ++i) {
        const double begin = static_cast<double>(i) * step;
        const double end   = begin + step;
        if (std::floor(begin + 1.0e-6) != std::floor(end - 1.0e-6)) {
            continue; // on an edge
        }
        const std::size_t index    = static_cast<std::size_t>(std::floor(begin + 1.0e-6));
        const float       expected = (index < samples.size()) ? samples[index] : samples[2 + ((index - 2) % 5)];
        ASSERT_FLOAT_EQ(values[i], expected) << i;
    }
}

} // namespace power_deluxe::test
