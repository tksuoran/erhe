#pragma once

#include "golden.hpp"

#include "erhe_bfxr/synth.hpp"

#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

// Golden cases run through the Synth interface. A comparison gives a text for a mismatch (doc/erhe/bfxr.md "Parity test").
namespace erhe::bfxr::test {

inline constexpr double sample_tolerance = 1e-5;
// For the parameters Bfxr takes from Math.pow
inline constexpr double pow_tolerance    = 1e-12;

class Generated_case
{
public:
    std::unique_ptr<Synth>     synth;
    std::optional<std::string> template_name;
    std::uint64_t              draws{0};
};

class Rendered_case
{
public:
    std::vector<float> samples;
    std::uint64_t      draws{0};
};

[[nodiscard]] auto run_steps  (const Synth_definition& definition, const Golden_case& golden) -> Generated_case;
[[nodiscard]] auto render_case(const Synth& synth, const Golden_case& golden) -> Rendered_case;

[[nodiscard]] auto compare_params     (const Params& expected, const Params& actual, double relative_tolerance) -> std::optional<std::string>;
[[nodiscard]] auto compare_generated  (const Synth_definition& definition, const Golden_case& golden, const Generated_case& actual) -> std::optional<std::string>;
[[nodiscard]] auto compare_samples    (std::span<const float> expected, std::span<const float> actual) -> std::optional<std::string>;
[[nodiscard]] auto compare_fingerprint(const Golden_case& golden, std::span<const float> actual) -> std::optional<std::string>;

} // namespace erhe::bfxr::test
