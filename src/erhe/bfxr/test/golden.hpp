#pragma once

#include "erhe_bfxr/definitions.hpp"
#include "erhe_bfxr/parameter_value.hpp"

#include <nlohmann/json.hpp>

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

// The files of src/erhe/bfxr/test/golden/ (scripts/bfxr_reference.py --help)
namespace erhe::bfxr::test {

[[nodiscard]] auto get_data_directory  () -> std::filesystem::path; // src/erhe/bfxr/data
[[nodiscard]] auto get_golden_directory() -> std::filesystem::path;

// These throw for what is missing or malformed, which fails the test
[[nodiscard]] auto read_json       (const std::filesystem::path& path) -> nlohmann::ordered_json;
[[nodiscard]] auto from_hex_float  (const std::string& text) -> double;
[[nodiscard]] auto from_hex_list   (const std::string& text) -> std::vector<double>;
[[nodiscard]] auto to_hex_float    (double value) -> std::string;
[[nodiscard]] auto to_floats       (const std::vector<double>& values) -> std::vector<float>;
[[nodiscard]] auto decode_parameter(const Parameter_definition& info, const nlohmann::ordered_json& json) -> Parameter_value;

// Sets the parameters of an object of the golden files; a name the synth does not have is a number
void decode_params(const Synth_definition& definition, const nlohmann::ordered_json& json, Params& params);

class Golden_case
{
public:
    std::string                id;
    std::uint32_t              seed{0};
    nlohmann::ordered_json     steps;
    std::optional<std::string> template_name;
    std::uint64_t              generate_draws{0};
    Params                     params; // all of them, in order
    std::uint64_t              render_draws{0};
    std::size_t                length{0};
    std::vector<float>         samples;
    std::vector<float>         rms;
};

[[nodiscard]] auto load_golden_cases(const Synth_definition& definition) -> std::vector<Golden_case>;

} // namespace erhe::bfxr::test
