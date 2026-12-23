#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace erhe::bfxr {

// AKWF waveforms, CC0 1.0, Adventure Kid
inline constexpr std::size_t akwf_length = 256;

using Akwf_table = std::array<std::uint16_t, akwf_length>;

extern const Akwf_table akwf_granular_0044;
extern const Akwf_table akwf_fmsynth_0012;
extern const Akwf_table akwf_hvoice_0012;

} // namespace erhe::bfxr
