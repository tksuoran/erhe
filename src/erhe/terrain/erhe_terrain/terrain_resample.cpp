#include "erhe_terrain/terrain_resample.hpp"
#include "erhe_terrain/terrain_data.hpp"

#include "erhe_verify/verify.hpp"

#include <glm/glm.hpp>

namespace erhe::terrain {

auto c_str(const Resample_direction direction) -> const char*
{
    switch (direction) {
        case Resample_direction::upsample:   return "upsample";
        case Resample_direction::downsample: return "downsample";
        default:                             return "?";
    }
}

auto get_resampled_sample_spacing(const float sample_spacing, const Resample_direction direction) -> float
{
    return (direction == Resample_direction::upsample) ? (0.5f * sample_spacing) : (2.0f * sample_spacing);
}

auto get_resampled_region_size(const int region_size, const Resample_direction direction) -> int
{
    return (direction == Resample_direction::upsample) ? (2 * region_size) : (region_size / 2);
}

auto get_resampled_sample_count(const Terrain_data& terrain, const Resample_direction direction) -> std::size_t
{
    const std::size_t region_size = static_cast<std::size_t>(get_resampled_region_size(terrain.get_region_size(), direction));
    return terrain.get_region_count() * region_size * region_size;
}

auto get_resample_problem(const Terrain_data& terrain, const Resample_direction direction) -> Resample_problem
{
    if (!is_valid_sample_spacing(get_resampled_sample_spacing(terrain.get_sample_spacing(), direction))) {
        return Resample_problem::sample_spacing;
    }
    if (!is_valid_region_size(get_resampled_region_size(terrain.get_region_size(), direction))) {
        return Resample_problem::region_size;
    }
    return Resample_problem::none;
}

namespace {

// The correctly rounded mean: the sum rounds once and the halving is exact, and a + b == b + a.
[[nodiscard]] auto mean(const float a, const float b) -> float
{
    return (a + b) * 0.5f;
}

void upsample_region(const Terrain_data& source, const glm::ivec2 coordinate, Region& target)
{
    const int           size   = source.get_region_size();
    const Region* const own    = source.find_region(coordinate);
    const Region* const right  = source.find_region(coordinate + glm::ivec2{1, 0});
    const Region* const down   = source.find_region(coordinate + glm::ivec2{0, 1});
    const Region* const corner = source.find_region(coordinate + glm::ivec2{1, 1});
    // (i, j) relative to the region's first sample, 0 .. size on each axis; nullptr where no region is allocated.
    const auto find = [&](const int i, const int j) -> const float* {
        const int           region_x = (i < size) ? 0 : 1;
        const int           region_z = (j < size) ? 0 : 1;
        const Region* const region   = (region_x == 0) ? ((region_z == 0) ? own : down) : ((region_z == 0) ? right : corner);
        if (region == nullptr) {
            return nullptr;
        }
        return &region->get_heights()[(static_cast<std::size_t>(j - (region_z * size)) * static_cast<std::size_t>(size)) + static_cast<std::size_t>(i - (region_x * size))];
    };
    // A new sample between old ones is the mean of its old sample and the partner, or the old sample without a partner.
    const auto between = [](const float h00, const float* const partner) -> float {
        return (partner != nullptr) ? mean(h00, *partner) : h00;
    };
    for (int j = 0; j < size; ++j) {
        for (int i = 0; i < size; ++i) {
            const float h00 = *find(i, j);
            target.set_height((2 * i),     (2 * j),     h00);
            target.set_height((2 * i) + 1, (2 * j),     between(h00, find(i + 1, j)));
            target.set_height((2 * i),     (2 * j) + 1, between(h00, find(i, j + 1)));
            target.set_height((2 * i) + 1, (2 * j) + 1, between(h00, find(i + 1, j + 1)));
            const Surface_sample surface = own->get_surface_sample(i, j);
            target.set_surface_sample((2 * i),     (2 * j),     surface);
            target.set_surface_sample((2 * i) + 1, (2 * j),     surface);
            target.set_surface_sample((2 * i),     (2 * j) + 1, surface);
            target.set_surface_sample((2 * i) + 1, (2 * j) + 1, surface);
        }
    }
}

void downsample_region(const Region& source, Region& target)
{
    const int size = target.get_size();
    for (int j = 0; j < size; ++j) {
        for (int i = 0; i < size; ++i) {
            target.set_height        (i, j, source.get_height        (2 * i, 2 * j));
            target.set_surface_sample(i, j, source.get_surface_sample(2 * i, 2 * j));
        }
    }
}

} // anonymous namespace

auto make_resampled_terrain(const Terrain_data& terrain, const Resample_direction direction) -> std::unique_ptr<Terrain_data>
{
    ERHE_VERIFY(get_resample_problem(terrain, direction) == Resample_problem::none);
    const int region_size = get_resampled_region_size(terrain.get_region_size(), direction);
    std::unique_ptr<Terrain_data> result = std::make_unique<Terrain_data>(
        get_resampled_sample_spacing(terrain.get_sample_spacing(), direction),
        region_size
    );
    for (const Region_map::value_type& entry : terrain.get_regions()) {
        std::unique_ptr<Region> region = std::make_unique<Region>(region_size);
        if (direction == Resample_direction::upsample) {
            upsample_region(terrain, entry.first, *region);
        } else {
            downsample_region(*entry.second, *region);
        }
        static_cast<void>(result->insert_region(entry.first, std::move(region)));
    }
    return result;
}

}
