#include "golden.hpp"
#include "parity.hpp"

#include "erhe_bfxr/synth_registry.hpp"

#include <gtest/gtest.h>

#include <string_view>

// What the editor asks a synth, against the golden cases
namespace erhe::bfxr::test {

namespace {

class Editor_state_test : public testing::TestWithParam<std::string_view>
{
};

[[nodiscard]] auto to_test_name(const testing::TestParamInfo<std::string_view>& info) -> std::string
{
    return std::string{info.param};
}

[[nodiscard]] auto read_names(const nlohmann::ordered_json& json, const char* const key) -> std::vector<std::string>
{
    return json.contains(key) ? json.at(key).get<std::vector<std::string>>() : std::vector<std::string>{};
}

} // anonymous namespace

TEST_P(Editor_state_test, disabled_and_hidden_parameters)
{
    const Synth_definition&        definition = get_definitions().get_synth(GetParam());
    const std::vector<Golden_case> cases      = load_golden_cases(definition);
    const nlohmann::ordered_json   file       = read_json(get_golden_directory() / "cases" / (definition.name + ".json"));
    ASSERT_EQ(file.at("cases").size(), cases.size());
    for (std::size_t i = 0; i < cases.size(); ++i) {
        const Generated_case     generated = run_steps(definition, cases[i]);
        std::vector<std::string> disabled;
        std::vector<std::string> hidden;
        for (const Params::Entry& entry : generated.synth->get_params()) {
            if (generated.synth->param_is_disabled(entry.name)) {
                disabled.push_back(entry.name);
            }
            if (generated.synth->param_is_hidden(entry.name)) {
                hidden.push_back(entry.name);
            }
        }
        const nlohmann::ordered_json& json = file.at("cases").at(i);
        EXPECT_EQ(disabled, read_names(json, "disabled")) << cases[i].id;
        EXPECT_EQ(hidden,   read_names(json, "hidden"  )) << cases[i].id;
    }
}

TEST_P(Editor_state_test, transition_texts)
{
    const Synth_definition&      definition = get_definitions().get_synth(GetParam());
    const std::unique_ptr<Synth> synth      = make_synth(GetParam());
    const nlohmann::ordered_json file       = read_json(get_golden_directory() / "cases" / (definition.name + ".json"));
    const nlohmann::ordered_json golden     = file.value("transition_values", nlohmann::ordered_json::object());
    for (const Parameter_definition& parameter : definition.parameters) {
        ASSERT_EQ(parameter.type == Parameter_type::transition, golden.contains(parameter.name)) << parameter.name;
        if (parameter.type != Parameter_type::transition) {
            continue;
        }
        const std::vector<double>      values = from_hex_list(golden.at(parameter.name).at("values").get<std::string>());
        const std::vector<std::string> texts  = golden.at(parameter.name).at("texts").get<std::vector<std::string>>();
        ASSERT_EQ(values.size(), texts.size());
        for (std::size_t i = 0; i < values.size(); ++i) {
            EXPECT_EQ(synth->format_transition_value(parameter.name, values[i]), texts[i]) << parameter.name << " " << values[i];
        }
    }
}

INSTANTIATE_TEST_SUITE_P(Synths, Editor_state_test, testing::ValuesIn(get_synth_names().begin(), get_synth_names().end()), to_test_name);

} // namespace erhe::bfxr::test
