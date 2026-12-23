#pragma once

#include <cstddef>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace erhe::bfxr {

class Random;

enum class Pd_operator { envelope, noise, mul, div, add, polyadd, clip, sqrt, osc, bp, lop, hip, vcf };

class Patch_input
{
public:
    std::optional<std::size_t> step; // an earlier step; a constant without it
    double                     constant{0.0};
};

class Patch_step
{
public:
    Pd_operator              operation;
    std::vector<Patch_input> inputs;
};

// js/audio/puredata_parser.js: pd_compile() makes the steps, run() is the function it gives. The last step is the outlet.
class Patch
{
public:
    // The patches are data of the library, so text that is no supported patch is fatal
    explicit Patch(std::string_view source);

    // Any number of threads can run one patch: all signals belong to the call
    [[nodiscard]] auto run(std::span<const float> envelope, Random& math_random) const -> std::vector<float>;

    [[nodiscard]] auto get_steps() const -> const std::vector<Patch_step>&;

private:
    std::vector<Patch_step> m_steps;
};

// puredata_functions[name] for a file of data/puredata/; all are parsed once, at the first call
[[nodiscard]] auto get_patch(std::string_view name) -> const Patch&;

} // namespace erhe::bfxr
