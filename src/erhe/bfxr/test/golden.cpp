#include "golden.hpp"

#include "erhe_file/file.hpp"

#include <fmt/format.h>

#include <cstdlib>
#include <sstream>
#include <stdexcept>

namespace erhe::bfxr::test {

auto get_data_directory() -> std::filesystem::path
{
    return std::filesystem::path{ERHE_BFXR_TEST_SOURCE_DIR} / "data";
}

auto get_golden_directory() -> std::filesystem::path
{
    return std::filesystem::path{ERHE_BFXR_TEST_SOURCE_DIR} / "test" / "golden";
}

auto read_json(const std::filesystem::path& path) -> nlohmann::ordered_json
{
    const std::optional<std::string> text = erhe::file::read("test data", path);
    if (!text.has_value()) {
        throw std::runtime_error{"cannot read " + path.string()};
    }
    return nlohmann::ordered_json::parse(text.value());
}

auto to_hex_float(const double value) -> std::string
{
    return fmt::format("{:a}", value);
}

auto from_hex_float(const std::string& text) -> double
{
    char*        end   = nullptr;
    const double value = std::strtod(text.c_str(), &end);
    if (text.empty() || (*end != '\0')) {
        throw std::runtime_error{"not a hexadecimal float: " + text};
    }
    return value;
}

auto from_hex_list(const std::string& text) -> std::vector<double>
{
    std::vector<double> values;
    std::istringstream  stream{text};
    std::string         word;
    while (stream >> word) {
        values.push_back(from_hex_float(word));
    }
    return values;
}

auto to_floats(const std::vector<double>& values) -> std::vector<float>
{
    std::vector<float> floats;
    floats.reserve(values.size());
    for (const double value : values) {
        floats.push_back(static_cast<float>(value));
    }
    return floats;
}

auto decode_parameter(const Parameter_definition& info, const nlohmann::ordered_json& json) -> Parameter_value
{
    if (json.is_number()) {
        return json.get<double>();
    }
    if (json.is_object()) {
        return Transition{
            .start = from_hex_float(json.at("start").get<std::string>()),
            .end   = from_hex_float(json.at("end"  ).get<std::string>()),
            .curve = json.at("curve").get<std::string>()
        };
    }
    const std::string text = json.get<std::string>();
    if (info.type == Parameter_type::text) {
        return text;
    }
    return from_hex_float(text);
}

auto load_golden_cases(const Synth_definition& definition) -> std::vector<Golden_case>
{
    const nlohmann::ordered_json file = read_json(get_golden_directory() / "cases" / (definition.name + ".json"));
    const auto decode = [&definition](Params& params, const nlohmann::ordered_json& json) {
        for (const auto& [name, value] : json.items()) {
            const Parameter_definition* const info = definition.find_parameter(name);
            if (info == nullptr) {
                throw std::runtime_error{definition.name + " has no parameter " + name};
            }
            params.set(name, decode_parameter(*info, value));
        }
    };

    std::vector<Golden_case> cases;
    Params                   defaults;
    for (const nlohmann::ordered_json& json : file.at("cases")) {
        Golden_case& entry = cases.emplace_back();
        entry.id             = json.at("id"            ).get<std::string>();
        entry.seed           = json.at("seed"          ).get<std::uint32_t>();
        entry.steps          = json.at("steps"         );
        entry.generate_draws = json.at("generate_draws").get<std::uint64_t>();
        entry.render_draws   = json.at("render_draws"  ).get<std::uint64_t>();
        entry.length         = json.at("length"        ).get<std::size_t>();
        entry.samples        = to_floats(from_hex_list(json.at("samples").get<std::string>()));
        entry.rms            = to_floats(from_hex_list(json.at("rms"    ).get<std::string>()));
        if (json.contains("template_name")) {
            entry.template_name = json.at("template_name").get<std::string>();
        }
        // "defaults" comes first and lists all parameters, the others list what differs from it
        entry.params = defaults;
        decode(entry.params, json.at("params"));
        if (entry.id == "defaults") {
            defaults = entry.params;
        }
    }
    if (cases.empty() || (cases.front().id != "defaults")) {
        throw std::runtime_error{definition.name + ": the golden file does not begin with the case defaults"};
    }
    return cases;
}

} // namespace erhe::bfxr::test
