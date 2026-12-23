#include "golden.hpp"

#include "erhe_bfxr/silhouette.hpp"

#include <gtest/gtest.h>

namespace erhe::bfxr::test {

TEST(Silhouette, matches_javascript)
{
    const nlohmann::ordered_json file = read_json(get_golden_directory() / "files" / "silhouette.json");
    ASSERT_FALSE(file.at("silhouettes").empty());
    std::vector<double> silhouette;
    for (const nlohmann::ordered_json& entry : file.at("silhouettes")) {
        SCOPED_TRACE(entry.at("name").get<std::string>());
        const std::vector<float> samples = to_floats(from_hex_list(entry.at("samples").get<std::string>()));
        generate_silhouette(samples, entry.at("height").get<int>(), silhouette);
        EXPECT_EQ(silhouette, from_hex_list(entry.at("silhouette").get<std::string>()));
    }
}

} // namespace erhe::bfxr::test
