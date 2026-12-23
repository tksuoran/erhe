#include "golden.hpp"

#include "erhe_bfxr/random.hpp"

#include <gtest/gtest.h>

namespace erhe::bfxr::test {

namespace {

void expect_stream(Random random, const nlohmann::ordered_json& values)
{
    for (const double value : from_hex_list(values.get<std::string>())) {
        EXPECT_EQ(random(), value);
    }
    EXPECT_EQ(random.get_draw_count(), 8u);
}

} // anonymous namespace

TEST(Random, matches_javascript)
{
    const nlohmann::ordered_json file = read_json(get_golden_directory() / "files" / "random.json");
    ASSERT_FALSE(file.at("from_seed").empty());
    ASSERT_FALSE(file.at("from_state").empty());
    for (const nlohmann::ordered_json& entry : file.at("from_seed")) {
        SCOPED_TRACE(entry.at("seed").get<std::string>());
        expect_stream(Random::from_seed(from_hex_float(entry.at("seed").get<std::string>())), entry.at("values"));
        expect_stream(Random{entry.at("state").get<std::uint32_t>()}, entry.at("values"));
    }
    for (const nlohmann::ordered_json& entry : file.at("from_state")) {
        SCOPED_TRACE(entry.at("state").dump());
        expect_stream(Random{entry.at("state").get<std::uint32_t>()}, entry.at("values"));
    }
}

} // namespace erhe::bfxr::test
