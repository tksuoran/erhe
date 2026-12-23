#pragma once

#include "erhe_bfxr/parameter_value.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Plays bfxr assets: text to Sound to samples (doc/erhe/bfxr.md "Decoding a sound").
// A failure gives no value and a message in out_error. Every function can run on any thread; a render can take
// most of a second, so a game decodes away from its frame.
namespace erhe::bfxr {

inline constexpr int sample_rate = 44100;

// What a .bfxr file holds
class Sound
{
public:
    std::string synth_type; // "Bfxr", "Birdr", ...
    std::string name;       // file_name of the file
    Params      params;     // all parameters of the synth, in the form of its current version
};

// The text of a .bfxr file
[[nodiscard]] auto parse_sound    (std::string_view text, std::string& out_error) -> std::optional<Sound>;
[[nodiscard]] auto serialize_sound(const Sound& sound) -> std::string;

// The sounds in the text of a .bcol file, without those of synths that no longer exist
[[nodiscard]] auto parse_collection(std::string_view text, std::string& out_error) -> std::optional<std::vector<Sound>>;

// Mono samples at sample_rate. The same sound and seed give the same samples; a parameter out of its range is clamped.
// Samples of Footsteppr can leave -1..1, so the player clamps.
[[nodiscard]] auto render_sound(const Sound& sound, std::uint32_t random_seed, std::string& out_error) -> std::optional<std::vector<float>>;

} // namespace erhe::bfxr
