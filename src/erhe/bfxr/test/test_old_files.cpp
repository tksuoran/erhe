#include "golden.hpp"
#include "parity.hpp"

#include "erhe_bfxr/js_json.hpp"
#include "erhe_bfxr/synth_registry.hpp"
#include "erhe_file/file.hpp"

#include <gtest/gtest.h>

namespace erhe::bfxr::test {

namespace {

class Old_file_test : public testing::TestWithParam<std::string_view>
{
};

[[nodiscard]] auto to_test_name(const testing::TestParamInfo<std::string_view>& info) -> std::string
{
    return std::string{info.param};
}

} // anonymous namespace

// Every .bfxr fixture of the synth, of the current version and of older ones, which apply_params() migrates
TEST_P(Old_file_test, parameters_are_migrated_as_by_the_page)
{
    const Synth_definition&      definition = get_definitions().get_synth(GetParam());
    const std::unique_ptr<Synth> synth      = make_synth(GetParam());
    if (!synth->is_ported() && !definition.methods.empty()) {
        GTEST_SKIP() << GetParam() << " is not ported";
    }
    const std::filesystem::path  directory = get_golden_directory() / "files";
    const nlohmann::ordered_json file      = read_json(directory / "sounds.json");
    int                          count     = 0;
    for (const nlohmann::ordered_json& entry : file.at("sounds")) {
        if (entry.at("synth") != definition.name) {
            continue;
        }
        const std::string name = entry.at("file").get<std::string>();
        SCOPED_TRACE(name);
        std::string                                 error;
        const std::optional<std::string>            text = erhe::file::read("fixture", directory / name);
        const std::optional<nlohmann::ordered_json> json = js::parse(text.value_or(""), error);
        ASSERT_TRUE(json.has_value()) << error;

        Params before;
        Params after;
        decode_params(definition, entry.at("before"), before);
        decode_params(definition, entry.at("after"),  after);
        synth->set_params(before);
        synth->apply_params(params_from_json(json->at("params")), Locks::ignore);
        const std::optional<std::string> difference = compare_params(after, synth->get_params(), 0.0);
        EXPECT_FALSE(difference.has_value()) << difference.value_or("");
        ++count;
    }
    EXPECT_GT(count, 0);
}

INSTANTIATE_TEST_SUITE_P(Synths, Old_file_test, testing::ValuesIn(get_synth_names().begin(), get_synth_names().end()), to_test_name);

} // namespace erhe::bfxr::test
