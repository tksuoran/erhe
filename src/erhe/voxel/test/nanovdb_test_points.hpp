#pragma once

// The point set the NanoVDB tests sample a grid at (Nanovdb.*, Pnanovdb.*).

#include "erhe_voxel/voxel.hpp"

#include <glm/glm.hpp>

#include <random>
#include <vector>

namespace erhe::voxel::test {

[[nodiscard]] inline auto make_nanovdb_test_points(const Grid& grid) -> std::vector<glm::vec3>
{
    const float voxel_size = grid.get_voxel_size();
    const float band       = grid.get_background();
    std::vector<glm::vec3> points;

    // Cell faces and voxel centers, negative coordinates included.
    for (int i = -3; i <= 3; ++i) {
        for (int j = -2; j <= 2; ++j) {
            for (int k = -2; k <= 2; ++k) {
                points.push_back(voxel_size * glm::vec3{static_cast<float>(i) + 0.5f, static_cast<float>(j), static_cast<float>(k) + 0.5f});
                points.push_back(voxel_size * glm::vec3{static_cast<float>(i), static_cast<float>(j) + 0.5f, static_cast<float>(k)});
            }
        }
    }
    // Leaf (8), lower node (128) and upper node (4096) borders on both sides.
    for (const int border : {8, 16, 128, 4096, -8, -128, -4096}) {
        for (const float d : {-0.5f, -0.001f, 0.0f, 0.001f, 0.5f}) {
            const float b = (static_cast<float>(border) + d) * voxel_size;
            points.push_back(glm::vec3{b, 0.0f, 0.0f});
            points.push_back(glm::vec3{0.0f, b, 0.0f});
            points.push_back(glm::vec3{0.0f, 0.0f, b});
            points.push_back(glm::vec3{b, b, 0.0f});
        }
    }
    // Cells whose base voxel is on the last row (one axis) or column (two axes) of an 8^3 block,
    // across the band's box: where that block is a tile beside a leaf, the 8 corners straddle the
    // tile and the leaf, so a sampler that wrongly takes the tile value at all 8 corners differs.
    {
        const erhe::math::Aabb band_box = grid.get_aabb();
        const glm::ivec3 lo_index = glm::ivec3{glm::floor((band_box.min - glm::vec3{band}) / voxel_size)} - glm::ivec3{8};
        const glm::ivec3 hi_index = glm::ivec3{glm::ceil ((band_box.max + glm::vec3{band}) / voxel_size)} + glm::ivec3{8};
        for (int x = lo_index.x; x <= hi_index.x; ++x) {
            for (int y = lo_index.y; y <= hi_index.y; ++y) {
                for (int z = lo_index.z; z <= hi_index.z; ++z) {
                    const int last_count =
                        (((x & 7) == 7) ? 1 : 0) + (((y & 7) == 7) ? 1 : 0) + (((z & 7) == 7) ? 1 : 0);
                    // Every last-row cell in one voxel of two (in a checkerboard), every last-column cell.
                    const bool take = (last_count >= 2) || ((last_count == 1) && (((x + y + z) & 1) == 0));
                    if (take) {
                        points.push_back(voxel_size * (glm::vec3{static_cast<float>(x), static_cast<float>(y), static_cast<float>(z)} + glm::vec3{0.5f, 0.25f, 0.75f}));
                    }
                }
            }
        }
    }
    // Seeded points, the box grown by twice the band reaches outside the band.
    const erhe::math::Aabb box = grid.get_aabb();
    const glm::vec3 lo = box.min - glm::vec3{2.0f * band};
    const glm::vec3 hi = box.max + glm::vec3{2.0f * band};
    std::mt19937 rng{12345};
    std::uniform_real_distribution<float> unit{0.0f, 1.0f};
    for (int n = 0; n < 4000; ++n) {
        points.push_back(lo + (hi - lo) * glm::vec3{unit(rng), unit(rng), unit(rng)});
    }
    // Far outside.
    points.push_back(glm::vec3{100.0f, -100.0f, 50.0f});
    points.push_back(glm::vec3{-1000.0f, 3.0f, -7.0f});
    return points;
}

} // namespace erhe::voxel::test
