#include "golden.hpp"
#include "parity.hpp"
#include "reference_tool.hpp"

#include "erhe_bfxr/embedded_data.hpp"
#include "erhe_bfxr/js_json.hpp"
#include "erhe_bfxr/synth_registry.hpp"
#include "erhe_file/file.hpp"

#include <fmt/format.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <map>
#include <random>

namespace erhe::bfxr::test {

namespace {

using Json = nlohmann::ordered_json;

class Temporary_directory
{
public:
    Temporary_directory()
        : path{std::filesystem::temp_directory_path() / fmt::format("erhe_bfxr_tests_{:08x}{:08x}", std::random_device{}(), std::random_device{}())}
    {
        std::filesystem::create_directories(path);
    }
    ~Temporary_directory() noexcept
    {
        std::error_code error;
        std::filesystem::remove_all(path, error);
    }
    Temporary_directory(const Temporary_directory&)            = delete;
    Temporary_directory& operator=(const Temporary_directory&) = delete;

    std::filesystem::path path;
};

// Key order counts
void expect_same_json(const std::string& where, const Json& javascript, const Json& committed)
{
    if (javascript.is_object() && committed.is_object()) {
        std::vector<std::string> javascript_keys;
        std::vector<std::string> committed_keys;
        for (const auto& [key, value] : javascript.items()) {
            javascript_keys.push_back(key);
        }
        for (const auto& [key, value] : committed.items()) {
            committed_keys.push_back(key);
        }
        EXPECT_EQ(javascript_keys, committed_keys) << where;
        for (const std::string& key : javascript_keys) {
            if (committed.contains(key)) {
                expect_same_json(where + "/" + key, javascript.at(key), committed.at(key));
            }
        }
    } else if (javascript.is_array() && committed.is_array()) {
        EXPECT_EQ(javascript.size(), committed.size()) << where;
        for (std::size_t i = 0; i < std::min(javascript.size(), committed.size()); ++i) {
            const Json&       item = javascript[i];
            const std::string name = (item.is_object() && item.contains("name")) ? item.at("name").get<std::string>() : std::to_string(i);
            expect_same_json(where + "/" + name, item, committed[i]);
        }
    } else {
        EXPECT_TRUE(javascript == committed) << where << ": JavaScript " << javascript.dump() << ", committed " << committed.dump();
    }
}

// Name to text, with the line ends of a checkout removed
[[nodiscard]] auto read_files(const std::filesystem::path& root) -> std::map<std::string, std::string>
{
    std::map<std::string, std::string> files;
    for (const std::filesystem::directory_entry& entry : std::filesystem::recursive_directory_iterator{root}) {
        if (entry.is_regular_file()) {
            std::string text = erhe::file::read("data file", entry.path()).value_or("");
            std::erase(text, '\r');
            files.emplace(entry.path().lexically_relative(root).generic_string(), std::move(text));
        }
    }
    return files;
}

[[nodiscard]] auto get_names(const std::map<std::string, std::string>& files) -> std::vector<std::string>
{
    std::vector<std::string> names;
    for (const auto& [name, text] : files) {
        names.push_back(name);
    }
    return names;
}

class Synth_definition_test : public testing::TestWithParam<std::string_view>
{
};

[[nodiscard]] auto to_test_name(const testing::TestParamInfo<std::string_view>& info) -> std::string
{
    return std::string{info.param};
}

} // anonymous namespace

TEST(Definitions, match_the_clone)
{
    if (!has_clone()) {
        GTEST_SKIP() << "ERHE_BFXR2_CLONE is not set";
    }
    const Temporary_directory directory;
    run_reference_tool("--data-dir \"" + erhe::file::to_string(directory.path) + "\" definitions");

    const std::map<std::string, std::string> javascript = read_files(directory.path);
    const std::map<std::string, std::string> committed  = read_files(get_data_directory());
    EXPECT_GT(javascript.size(), 24u);
    EXPECT_EQ(get_names(javascript), get_names(committed));
    for (const auto& [name, text] : javascript) {
        const auto i = committed.find(name);
        if (i == committed.end()) {
            continue; // reported by the names above
        }
        if (name.ends_with(".json")) {
            expect_same_json(name, Json::parse(text), Json::parse(i->second));
        } else {
            EXPECT_TRUE(text == i->second) << name;
        }
    }
}

TEST(Definitions, the_library_holds_the_committed_files)
{
    std::map<std::string, std::string> embedded;
    for (const Embedded_file& file : get_embedded_files()) {
        embedded.emplace(file.name, file.data);
    }
    std::map<std::string, std::string> committed = read_files(get_data_directory());
    for (const std::string name : {"LICENSE", "LICENSE-Footsteppr"}) {
        std::string licence = erhe::file::read("licence", get_data_directory() / ".." / name).value_or("");
        std::erase(licence, '\r');
        EXPECT_FALSE(licence.empty());
        committed.emplace("../" + name, std::move(licence));
    }
    EXPECT_EQ(get_names(embedded), get_names(committed));
    for (const auto& [name, text] : committed) {
        EXPECT_TRUE(embedded[name] == text) << name;
    }
}

TEST(Definitions, name_the_registered_synths)
{
    const std::vector<Synth_definition>& synths = get_definitions().get_synths();
    EXPECT_TRUE(std::ranges::equal(synths, get_synth_names(), {}, &Synth_definition::name));
    for (const Synth_definition& synth : synths) {
        ASSERT_NE(make_synth(synth.name), nullptr);
        EXPECT_EQ(make_synth(synth.name)->get_name(), synth.name);
    }
    EXPECT_EQ(make_synth("Stackr"), nullptr);
    EXPECT_EQ(get_definitions().get_display_name("Mixr"), "Mixfxr");
    EXPECT_EQ(get_definitions().get_display_name("Stackr"), "Stackr");
    EXPECT_TRUE(get_definitions().get_puredata_patch("snow").starts_with("#N"));
}

TEST(Definitions, collate_the_templates_as_javascript)
{
    const Json file     = read_json(get_golden_directory() / "files" / "template_bounds.json");
    Json       expected = Json::object();
    for (const auto& [name, templates] : file.at("templates").items()) {
        // JavaScript lists two synths without a template
        if (!templates.empty()) {
            expected[name] = templates;
        }
    }
    Json       actual   = Json::object();
    for (const Synth_definition& synth : get_definitions().get_synths()) {
        for (const Template_bounds& bounds : synth.template_bounds) {
            Json varieties = Json::object();
            for (const Template_variety& variety : bounds.varieties) {
                Json values = Json::object();
                for (const Ordered_map<std::vector<Parameter_value>>::Entry& entry : variety.values) {
                    for (const Parameter_value& value : entry.value) {
                        values[entry.name].push_back(value_to_json(value));
                    }
                }
                varieties[variety.name] = values;
            }
            actual[synth.name][bounds.name] = varieties;
        }
    }
    expect_same_json("templates", expected, actual);
}

TEST_P(Synth_definition_test, defaults_match_javascript)
{
    const std::vector<Golden_case> cases = load_golden_cases(get_definitions().get_synth(GetParam()));
    const std::unique_ptr<Synth>   synth = make_synth(GetParam());
    for (const Params& params : {synth->default_params(), synth->get_params()}) {
        const std::optional<std::string> difference = compare_params(cases.front().params, params, 0.0);
        EXPECT_FALSE(difference.has_value()) << GetParam() << ": " << difference.value_or("");
    }
}

INSTANTIATE_TEST_SUITE_P(Synths, Synth_definition_test, testing::ValuesIn(get_synth_names().begin(), get_synth_names().end()), to_test_name);

} // namespace erhe::bfxr::test
