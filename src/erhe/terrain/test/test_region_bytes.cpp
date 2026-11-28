#include "erhe_terrain/region_bytes.hpp"
#include "erhe_terrain/terrain_data.hpp"
#include "erhe_terrain/terrain_fill.hpp"

#include <gtest/gtest.h>

#include <cstring>
#include <limits>
#include <vector>

namespace {

using erhe::terrain::Region;
using erhe::terrain::Region_read_result;

auto make_region() -> Region
{
    erhe::terrain::Terrain_data terrain{1.0f, 64};
    terrain.add_region(glm::ivec2{3, -2});
    erhe::terrain::fill_region(
        terrain,
        glm::ivec2{3, -2},
        erhe::terrain::Region_fill{.kind = erhe::terrain::Fill_kind::noise, .height = 1.0f, .noise = {.amplitude = 20.0f, .feature_size = 30.0f, .octave_count = 6, .seed = 99u}}
    );
    Region region = *terrain.find_region(glm::ivec2{3, -2});
    // Values whose bits a decimal round trip could lose.
    region.set_height(0, 0, -0.0f);
    region.set_height(1, 0, std::numeric_limits<float>::denorm_min());
    region.set_height(2, 0, 0x1.fffffep+127f);
    return region;
}

TEST(Terrain_region_bytes, round_trip_bit_for_bit)
{
    const Region           region = make_region();
    std::vector<std::byte> bytes;
    erhe::terrain::write_region_bytes(region, bytes);
    EXPECT_EQ(bytes.size(), erhe::terrain::get_region_byte_size(64));
    EXPECT_EQ(bytes.size(), 12u + (64u * 64u * 4u));
    // The header starts with "ERTR".
    EXPECT_EQ(static_cast<char>(bytes[0]), 'E');
    EXPECT_EQ(static_cast<char>(bytes[1]), 'R');
    EXPECT_EQ(static_cast<char>(bytes[2]), 'T');
    EXPECT_EQ(static_cast<char>(bytes[3]), 'R');

    Region read{64};
    ASSERT_EQ(erhe::terrain::read_region_bytes(bytes, 64, read), Region_read_result::ok);
    ASSERT_EQ(read.get_heights().size(), region.get_heights().size());
    EXPECT_EQ(std::memcmp(read.get_heights().data(), region.get_heights().data(), region.get_heights().size_bytes()), 0);

    // Writing the read region gives the same bytes.
    std::vector<std::byte> again;
    erhe::terrain::write_region_bytes(read, again);
    EXPECT_EQ(again, bytes);
}

TEST(Terrain_region_bytes, rejects_truncated_and_mismatched_payloads)
{
    const Region           region = make_region();
    std::vector<std::byte> bytes;
    erhe::terrain::write_region_bytes(region, bytes);

    Region read{64};
    const std::span<const std::byte> all{bytes};
    EXPECT_EQ(erhe::terrain::read_region_bytes(all.first(0), 64, read), Region_read_result::truncated);
    EXPECT_EQ(erhe::terrain::read_region_bytes(all.first(11), 64, read), Region_read_result::truncated);
    EXPECT_EQ(erhe::terrain::read_region_bytes(all.first(bytes.size() - 1), 64, read), Region_read_result::truncated);

    std::vector<std::byte> longer = bytes;
    longer.push_back(std::byte{0});
    EXPECT_EQ(erhe::terrain::read_region_bytes(longer, 64, read), Region_read_result::trailing_bytes);

    std::vector<std::byte> bad_magic = bytes;
    bad_magic[0] = std::byte{'X'};
    EXPECT_EQ(erhe::terrain::read_region_bytes(bad_magic, 64, read), Region_read_result::bad_magic);

    std::vector<std::byte> bad_version = bytes;
    bad_version[4] = std::byte{2};
    EXPECT_EQ(erhe::terrain::read_region_bytes(bad_version, 64, read), Region_read_result::unsupported_version);

    Region other_size{128};
    EXPECT_EQ(erhe::terrain::read_region_bytes(bytes, 128, other_size), Region_read_result::size_mismatch);

    // A rejected payload leaves the target as it was.
    for (const float height : read.get_heights()) {
        EXPECT_EQ(height, 0.0f);
    }
}


TEST(Terrain_region_bytes, rejects_non_finite_heights)
{
    const Region           region = make_region();
    std::vector<std::byte> bytes;
    erhe::terrain::write_region_bytes(region, bytes);
    const std::uint32_t patterns[] = {0x7fc00000u, 0x7f800000u, 0xff800000u}; // NaN, +inf, -inf
    for (const std::uint32_t pattern : patterns) {
        std::vector<std::byte> bad = bytes;
        const std::size_t offset = 12u + (4u * 1000u);
        for (std::size_t b = 0; b < 4; ++b) {
            bad[offset + b] = static_cast<std::byte>((pattern >> (8u * b)) & 0xffu);
        }
        Region read{64};
        EXPECT_EQ(erhe::terrain::read_region_bytes(bad, 64, read), Region_read_result::non_finite_height);
        EXPECT_EQ(read.get_height(0, 0), 0.0f);
        EXPECT_EQ(read.get_height(8, 15), 0.0f);
    }
}

}
