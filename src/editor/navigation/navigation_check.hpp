#pragma once

#include <cstdint>
#include <span>
#include <string>

struct dtNavMeshParams;

namespace editor {

class Navigation_build_settings;

// Each returns the reason why the values cannot be used, or an empty string (doc/editor/navigation.md "Checks").
[[nodiscard]] auto get_navigation_settings_error(const Navigation_build_settings& settings) -> std::string;
[[nodiscard]] auto get_detour_params_error      (const dtNavMeshParams& params, std::uint32_t tile_count) -> std::string;
// Detour's queries have the place in a tile as a 16-bit count of steps; quantization: steps per meter.
[[nodiscard]] auto get_detour_extent_error      (std::span<const float, 3> bounds_min, std::span<const float, 3> bounds_max, float quantization) -> std::string;
[[nodiscard]] auto get_detour_tile_error        (const dtNavMeshParams& params, std::span<const std::uint8_t> tile) -> std::string;

} // namespace editor
