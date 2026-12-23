#pragma once

#include <memory>
#include <span>
#include <string>
#include <string_view>

namespace erhe::bfxr {

class Synth;

// The synths of this build in tab order
[[nodiscard]] auto get_synth_names() -> std::span<const std::string_view>;

// A new synth with its default parameters; nullptr for a name that is no synth
[[nodiscard]] auto make_synth(std::string_view name) -> std::unique_ptr<Synth>;

// A synth of bfxr2 that this build does not have (ERHE_BFXR_FOOTSTEPPR), and the text that tells it
[[nodiscard]] auto is_left_out(std::string_view name) -> bool;
[[nodiscard]] auto make_left_out_message(std::string_view name) -> std::string;

} // namespace erhe::bfxr
