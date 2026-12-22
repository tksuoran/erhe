#include "level/kit_random.hpp"

#include <gtest/gtest.h>

#include <cstdint>
#include <string_view>

// Every seeded shape and layout is drawn from this sequence, so it never changes: splitmix64 over the seed and the
// FNV-1a hash of the stream name, computed apart from this code.
TEST(Kit_random, sequence_is_pinned)
{
    class Case
    {
    public:
        int              seed;
        std::string_view stream;
        uint32_t         draws[4];
    };
    constexpr Case cases[] = {
        {1, "random", {4256901097u, 2491045727u, 2141456809u, 4219560972u}},
        {-3, "layout scatter", {3193460287u, 3052452314u, 4045491496u, 3688935265u}},
        {0, "", {2657896199u, 1458408534u, 134004824u, 1180199163u}},
    };
    for (const Case& entry : cases) {
        editor::Kit_random random{entry.seed, entry.stream};
        for (const uint32_t draw : entry.draws) {
            EXPECT_EQ(random.next_u32(), draw) << entry.stream;
        }
    }
    editor::Kit_random unnamed{5};
    EXPECT_EQ(unnamed.next_u32(), 820114604u);
}

TEST(Kit_random, skip_is_that_many_draws)
{
    editor::Kit_random drawn{7, "skip"};
    for (int i = 0; i < 100; ++i) {
        static_cast<void>(drawn.next_u32());
    }
    editor::Kit_random skipped{7, "skip"};
    skipped.skip(0);
    skipped.skip(100);
    EXPECT_EQ(skipped.next_u32(), drawn.next_u32());
}
