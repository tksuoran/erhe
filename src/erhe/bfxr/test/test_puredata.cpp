#include "golden.hpp"

#include "erhe_bfxr/puredata.hpp"
#include "erhe_bfxr/puredata_parser.hpp"
#include "erhe_bfxr/random.hpp"

#include <fmt/format.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <regex>
#include <stdexcept>

namespace erhe::bfxr::test {

namespace {

using Json = nlohmann::ordered_json;

[[nodiscard]] auto read_puredata() -> Json
{
    return read_json(get_golden_directory() / "files" / "puredata.json");
}

class Puredata_operator : public testing::TestWithParam<const char*>
{
protected:
    // The output for the operands of the golden file
    [[nodiscard]] auto call(const Json& file, const Json& entry) const -> std::vector<float>
    {
        const std::string  name   = GetParam();
        const std::size_t  length = file.at("stream_length").get<std::size_t>();
        const Json&        args   = entry.at("args");
        const auto         signal = [&file, &args](const std::size_t i) -> std::vector<float> {
            return to_floats(from_hex_list(file.at("signals").at(args.at(i).get<std::string>()).get<std::string>()));
        };
        if (name == "pd_c") {
            const Pd_signal    constant = pd_c(from_hex_float(args.at(0).get<std::string>()));
            std::vector<float> result;
            for (std::size_t i = 0; i < length; ++i) {
                result.push_back(static_cast<float>(constant[i]));
            }
            return result;
        }
        if (name == "pd_noise") {
            Random                   random{file.at("seed").get<std::uint32_t>()};
            const std::vector<float> result = pd_noise(length, random);
            EXPECT_EQ(random.get_draw_count(), length);
            return result;
        }
        const std::vector<float> a = signal(0);
        const std::vector<float> b = (args.size() > 1) ? signal(1) : std::vector<float>{};
        const std::vector<float> c = (args.size() > 2) ? signal(2) : std::vector<float>{};
        if (name == "pd_mul")     return pd_mul (a, b);
        if (name == "pd_div")     return pd_div (a, b);
        if (name == "pd_add")     return pd_add (a, b);
        if (name == "pd_polyadd") return pd_polyadd(std::array{&a, &b, &c});
        if (name == "pd_clip")    return pd_clip(a, b, c);
        if (name == "pd_sqrt")    return pd_sqrt(a);
        if (name == "pd_osc")     return pd_osc (a);
        if (name == "pd_bp")      return pd_bp  (a, b, c);
        if (name == "pd_lop")     return pd_lop (a, b);
        if (name == "pd_hip")     return pd_hip (a, b);
        if (name == "pd_vcf")     return pd_vcf (a, b, c);
        throw std::runtime_error{"no operator " + name};
    }
};

constexpr std::array c_operators{
    "pd_mul", "pd_div", "pd_add", "pd_polyadd", "pd_clip", "pd_sqrt", "pd_osc", "pd_bp", "pd_lop", "pd_hip", "pd_vcf", "pd_c", "pd_noise"
};

[[nodiscard]] auto get_function_name(const Pd_operator operation) -> std::string
{
    switch (operation) {
        case Pd_operator::envelope: return "envelope_signal";
        case Pd_operator::noise:    return "pd_noise";
        case Pd_operator::mul:      return "pd_mul";
        case Pd_operator::div:      return "pd_div";
        case Pd_operator::add:      return "pd_add";
        case Pd_operator::polyadd:  return "pd_polyadd";
        case Pd_operator::clip:     return "pd_clip";
        case Pd_operator::sqrt:     return "pd_sqrt";
        case Pd_operator::osc:      return "pd_osc";
        case Pd_operator::bp:       return "pd_bp";
        case Pd_operator::lop:      return "pd_lop";
        case Pd_operator::hip:      return "pd_hip";
        case Pd_operator::vcf:      return "pd_vcf";
    }
    return {};
}

// The JavaScript of a patch, with the variables numbered in the order of their lines
[[nodiscard]] auto to_javascript(const Patch& patch) -> std::vector<std::string>
{
    std::vector<std::string> lines;
    std::vector<std::string> expressions; // how a later step names each step
    for (const Patch_step& step : patch.get_steps()) {
        std::string call = get_function_name(step.operation);
        if (step.operation != Pd_operator::envelope) {
            std::string separator = "(";
            for (const Patch_input& input : step.inputs) {
                call += separator + (input.step.has_value() ? expressions.at(input.step.value()) : fmt::format("pd_c({:a})", input.constant));
                separator = ",";
            }
            call += step.inputs.empty() ? "()" : ")";
        }
        if (step.operation == Pd_operator::polyadd) {
            expressions.push_back(call); // JavaScript has it inside the call that uses it
            continue;
        }
        expressions.push_back(fmt::format("s_{}", lines.size()));
        lines.push_back(fmt::format("const {} = {};", expressions.back(), call));
    }
    lines.push_back(fmt::format("const s_{} = {};", lines.size(), expressions.back()));
    lines.push_back(fmt::format("return s_{};", lines.size() - 1));
    return lines;
}

// Numbers the variables as to_javascript() does and writes the constants as hexadecimal floats
[[nodiscard]] auto normalize(const std::string& line, std::map<std::string, std::size_t>& numbers) -> std::string
{
    static const std::regex pattern{R"(s_(\d+)|pd_c\(([^)]*)\))"};
    std::string             result;
    std::string             rest = line;
    std::smatch             match;
    while (std::regex_search(rest, match, pattern)) {
        result += match.prefix().str();
        if (match[1].matched) {
            result += fmt::format("s_{}", numbers.try_emplace(match[1].str(), numbers.size()).first->second);
        } else {
            result += fmt::format("pd_c({:a})", std::stod(match[2].str()));
        }
        rest = match.suffix().str();
    }
    return result + rest;
}

} // anonymous namespace

TEST_P(Puredata_operator, matches_javascript)
{
    const Json  file      = read_puredata();
    const Json& operators = file.at("operators");
    const auto  entry     = std::find_if(operators.begin(), operators.end(), [](const Json& json) { return json.at("name") == GetParam(); });
    ASSERT_NE(entry, operators.end());
    const std::vector<float> expected = to_floats(from_hex_list(entry->at("output").get<std::string>()));
    const std::vector<float> actual   = call(file, *entry);
    ASSERT_EQ(actual.size(), expected.size());

    // These two read a table made with the cos() of the platform, the others are exact everywhere
    const std::string name      = GetParam();
    const float       tolerance = ((name == "pd_osc") || (name == "pd_vcf")) ? 1e-5f : 0.0f;
    for (std::size_t i = 0; i < expected.size(); ++i) {
        if (std::isnan(expected[i])) {
            EXPECT_TRUE(std::isnan(actual[i])) << "at " << i;
        } else {
            EXPECT_NEAR(actual[i], expected[i], tolerance) << "at " << i;
        }
    }
}

INSTANTIATE_TEST_SUITE_P(Operators, Puredata_operator, testing::ValuesIn(c_operators), [](const auto& info) { return std::string{info.param}; });

TEST(Puredata, every_operator_of_the_golden_file_is_tested)
{
    const Json               file = read_puredata();
    std::vector<std::string> names;
    for (const Json& entry : file.at("operators")) {
        names.push_back(entry.at("name").get<std::string>());
    }
    EXPECT_EQ(names, std::vector<std::string>(c_operators.begin(), c_operators.end()));
}

TEST(Puredata, patches_compile_as_in_javascript)
{
    const Json file = read_puredata();
    ASSERT_EQ(file.at("compiled").size(), 5u);
    for (const auto& [name, lines] : file.at("compiled").items()) {
        std::map<std::string, std::size_t> numbers;
        std::vector<std::string>           expected;
        for (const Json& line : lines) {
            expected.push_back(normalize(line.get<std::string>(), numbers));
        }
        EXPECT_EQ(to_javascript(get_patch(name)), expected) << name;
    }
}

} // namespace erhe::bfxr::test
