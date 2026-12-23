#pragma once

#include <memory>
#include <span>
#include <string_view>

namespace erhe::bfxr {

class Synth;

// The 23 synths in tab order
[[nodiscard]] auto get_synth_names() -> std::span<const std::string_view>;

// A new synth with its default parameters; nullptr for a name that is no synth
[[nodiscard]] auto make_synth(std::string_view name) -> std::unique_ptr<Synth>;

} // namespace erhe::bfxr
