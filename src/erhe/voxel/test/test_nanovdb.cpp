// Tests for erhe::voxel::Grid::to_nanovdb (doc/erhe/voxel.md "NanoVDB").

#include "erhe_voxel/voxel.hpp"

#include <gtest/gtest.h>

#include <nanovdb/NanoVDB.h>
#include <nanovdb/math/HalfLite.h>
#include <nanovdb/math/SampleFromVoxels.h>

#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <random>
#include <string>
#include <type_traits>
#include <vector>

namespace {

using erhe::voxel::Grid;
using erhe::voxel::Grid_create_info;
using erhe::voxel::Nanovdb_value_type;

// NanoVDB needs a 32-byte aligned buffer; a vector of words only guarantees less.
class Aligned_buffer
{
public:
    explicit Aligned_buffer(const std::vector<std::uint32_t>& words)
        : m_storage(words.size() + 8)
    {
        void* p = m_storage.data();
        const std::uintptr_t a = (reinterpret_cast<std::uintptr_t>(p) + 31u) & ~static_cast<std::uintptr_t>(31u);
        m_data = reinterpret_cast<std::uint32_t*>(a);
        std::memcpy(m_data, words.data(), words.size() * sizeof(std::uint32_t));
    }
    [[nodiscard]] auto data() const -> const void* { return m_data; }

private:
    std::vector<std::uint32_t> m_storage;
    std::uint32_t*             m_data{nullptr};
};

[[nodiscard]] auto make_points(const Grid& grid) -> std::vector<glm::vec3>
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
    for (const int border : {8, 16, 128, -8, -128}) {
        for (const float d : {-0.5f, -0.001f, 0.0f, 0.001f, 0.5f}) {
            const float b = (static_cast<float>(border) + d) * voxel_size;
            points.push_back(glm::vec3{b, 0.0f, 0.0f});
            points.push_back(glm::vec3{0.0f, b, 0.0f});
            points.push_back(glm::vec3{0.0f, 0.0f, b});
            points.push_back(glm::vec3{b, b, 0.0f});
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

// NanoVDB's sampler needs arithmetic on the value type, which Half (raw 16 bits) has none of.
template<typename Accessor>
[[nodiscard]] auto sample_half(const Accessor& accessor, const nanovdb::Vec3d& index) -> double
{
    const nanovdb::Vec3d f{std::floor(index[0]), std::floor(index[1]), std::floor(index[2])};
    const nanovdb::Coord c{static_cast<int>(f[0]), static_cast<int>(f[1]), static_cast<int>(f[2])};
    const double         t[3] = {index[0] - f[0], index[1] - f[1], index[2] - f[2]};
    double               result = 0.0;
    for (int n = 0; n < 8; ++n) {
        const int    dx = n & 1;
        const int    dy = (n >> 1) & 1;
        const int    dz = (n >> 2) & 1;
        const double w  = (dx != 0 ? t[0] : 1.0 - t[0]) * (dy != 0 ? t[1] : 1.0 - t[1]) * (dz != 0 ? t[2] : 1.0 - t[2]);
        const nanovdb::Half h = accessor.getValue(nanovdb::Coord{c[0] + dx, c[1] + dy, c[2] + dz});
        result += w * static_cast<double>(nanovdb::math::HalfToFloat(h.raw));
    }
    return result;
}

template<typename Sampler, typename Accessor>
[[nodiscard]] auto sample_nano(Sampler& sampler, const Accessor&, const nanovdb::Vec3d& index) -> double
{
    return static_cast<double>(sampler(index));
}

template<typename Build_type>
[[nodiscard]] auto max_error_voxels(const Grid& grid, const std::vector<std::uint32_t>& words) -> double
{
    const Aligned_buffer buffer{words};
    const nanovdb::NanoGrid<Build_type>* nano_grid = reinterpret_cast<const nanovdb::NanoGrid<Build_type>*>(buffer.data());
    EXPECT_TRUE(nano_grid->isValid());
    EXPECT_TRUE(nano_grid->isLevelSet());

    const typename nanovdb::NanoGrid<Build_type>::AccessorType accessor = nano_grid->getAccessor();
    nanovdb::math::SampleFromVoxels<typename nanovdb::NanoGrid<Build_type>::AccessorType, 1, false> sampler{accessor};

    const std::vector<glm::vec3> points     = make_points(grid);
    const double                 voxel_size = static_cast<double>(grid.get_voxel_size());
    double                       max_error  = 0.0;
    for (const glm::vec3& p : points) {
        const nanovdb::Vec3d index = nano_grid->worldToIndex(nanovdb::Vec3d{p.x, p.y, p.z});
        double value = 0.0;
        if constexpr (std::is_same_v<Build_type, nanovdb::Half>) {
            value = sample_half(accessor, index);
        } else {
            value = sample_nano(sampler, accessor, index);
        }
        const double expected = static_cast<double>(grid.sample(p));
        max_error = std::max(max_error, std::abs(value - expected) / voxel_size);
    }
    return max_error;
}

} // namespace

TEST(Nanovdb, sample_matches_grid)
{
    Grid_create_info create_info{};
    create_info.voxel_size = 0.05f;
    const Grid sphere  = Grid::make_sphere (create_info, glm::vec3{0.0f}, 0.5f);
    const Grid capsule = Grid::make_capsule(create_info, glm::vec3{-0.4f, 0.1f, 0.0f}, glm::vec3{0.6f, -0.2f, 0.3f}, 0.15f, 0.25f);

    struct Case
    {
        Nanovdb_value_type value_type;
        double             tolerance_voxels;
        const char*        name;
    };
    const Case cases[] = {
        {Nanovdb_value_type::float32, 1e-4, "float32"},
        {Nanovdb_value_type::half16,  0.01, "half16" },
        {Nanovdb_value_type::fp8,     0.03, "fp8"    },
        {Nanovdb_value_type::fp16,    1e-3, "fp16"   }
    };
    for (const Grid* grid : {&sphere, &capsule}) {
        for (const Case& c : cases) {
            const std::vector<std::uint32_t> words = grid->to_nanovdb(c.value_type);
            ASSERT_GT(words.size(), 0u) << c.name;
            std::uint64_t magic = 0;
            std::memcpy(&magic, words.data(), sizeof(magic));
            EXPECT_EQ(magic, static_cast<std::uint64_t>(NANOVDB_MAGIC_GRID)) << c.name;

            double error = 0.0;
            switch (c.value_type) {
                case Nanovdb_value_type::float32: error = max_error_voxels<float        >(*grid, words); break;
                case Nanovdb_value_type::half16:  error = max_error_voxels<nanovdb::Half>(*grid, words); break;
                case Nanovdb_value_type::fp8:     error = max_error_voxels<nanovdb::Fp8 >(*grid, words); break;
                case Nanovdb_value_type::fp16:    error = max_error_voxels<nanovdb::Fp16>(*grid, words); break;
            }
            RecordProperty(c.name, std::to_string(error));
            GTEST_LOG_(INFO) << c.name << " words " << words.size() << " max error (voxels) " << error;
            EXPECT_LE(error, c.tolerance_voxels) << c.name;
        }
    }
}
