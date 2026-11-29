#pragma once

#include <cstddef>
#include <memory>

namespace erhe::terrain {

class Terrain_data;

// Upsample doubles the sample resolution along both axes, downsample halves it (doc/erhe/terrain.md "Resampling").
enum class Resample_direction : unsigned int
{
    upsample = 0,
    downsample
};

[[nodiscard]] auto c_str(Resample_direction direction) -> const char*;

// Why a terrain does not resample: the new sample spacing or region size is outside the library's limits.
enum class Resample_problem : unsigned int
{
    none = 0,
    sample_spacing,
    region_size
};

[[nodiscard]] auto get_resampled_sample_spacing(float sample_spacing, Resample_direction direction) -> float;
[[nodiscard]] auto get_resampled_region_size   (int region_size, Resample_direction direction) -> int;
[[nodiscard]] auto get_resampled_sample_count  (const Terrain_data& terrain, Resample_direction direction) -> std::size_t;
[[nodiscard]] auto get_resample_problem        (const Terrain_data& terrain, Resample_direction direction) -> Resample_problem;

// The resampled copy: the same region coordinates and world extent; get_resample_problem() must be none (ERHE_VERIFY).
[[nodiscard]] auto make_resampled_terrain(const Terrain_data& terrain, Resample_direction direction) -> std::unique_ptr<Terrain_data>;

}
