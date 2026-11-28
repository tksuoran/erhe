#include "erhe_terrain/region_bytes.hpp"
#include "erhe_terrain/terrain_data.hpp"
#include "erhe_terrain/terrain_log.hpp"

#include "erhe_verify/verify.hpp"

#include <bit>
#include <cmath>

namespace erhe::terrain {

namespace {

void put_u32(std::vector<std::byte>& out, const std::uint32_t value)
{
    for (std::uint32_t shift = 0; shift < 32; shift += 8) {
        out.push_back(static_cast<std::byte>((value >> shift) & 0xffu));
    }
}

auto get_u32(const std::span<const std::byte> bytes, const std::size_t offset) -> std::uint32_t
{
    std::uint32_t value = 0;
    for (std::uint32_t i = 0; i < 4; ++i) {
        value |= static_cast<std::uint32_t>(bytes[offset + i]) << (8u * i);
    }
    return value;
}

}

auto c_str(const Region_read_result result) -> const char*
{
    switch (result) {
        case Region_read_result::ok:                  return "ok";
        case Region_read_result::truncated:           return "truncated";
        case Region_read_result::bad_magic:           return "bad magic";
        case Region_read_result::unsupported_version: return "unsupported version";
        case Region_read_result::size_mismatch:       return "region size mismatch";
        case Region_read_result::trailing_bytes:      return "trailing bytes";
        case Region_read_result::non_finite_height:   return "non-finite height";
    }
    return "?";
}

auto get_region_byte_size(const int region_size) -> std::size_t
{
    const std::size_t sample_count = static_cast<std::size_t>(region_size) * static_cast<std::size_t>(region_size);
    return region_bytes_header_size + (sample_count * sizeof(float));
}

void write_region_bytes(const Region& region, std::vector<std::byte>& out)
{
    out.clear();
    out.reserve(get_region_byte_size(region.get_size()));
    put_u32(out, region_bytes_magic);
    put_u32(out, region_bytes_version);
    put_u32(out, static_cast<std::uint32_t>(region.get_size()));
    for (const float height : region.get_heights()) {
        put_u32(out, std::bit_cast<std::uint32_t>(height));
    }
}

auto read_region_bytes(const std::span<const std::byte> bytes, const int expected_region_size, Region& out) -> Region_read_result
{
    ERHE_VERIFY(out.get_size() == expected_region_size);
    Region_read_result result = Region_read_result::ok;
    if (bytes.size() < region_bytes_header_size) {
        result = Region_read_result::truncated;
    } else if (get_u32(bytes, 0) != region_bytes_magic) {
        result = Region_read_result::bad_magic;
    } else if (get_u32(bytes, 4) != region_bytes_version) {
        result = Region_read_result::unsupported_version;
    } else if (get_u32(bytes, 8) != static_cast<std::uint32_t>(expected_region_size)) {
        result = Region_read_result::size_mismatch;
    } else if (bytes.size() < get_region_byte_size(expected_region_size)) {
        result = Region_read_result::truncated;
    } else if (bytes.size() > get_region_byte_size(expected_region_size)) {
        result = Region_read_result::trailing_bytes;
    } else {
        const std::size_t sample_count = out.get_heights().size();
        for (std::size_t i = 0; i < sample_count; ++i) {
            if (!std::isfinite(std::bit_cast<float>(get_u32(bytes, region_bytes_header_size + (4 * i))))) {
                result = Region_read_result::non_finite_height;
                break;
            }
        }
    }
    if (result != Region_read_result::ok) {
        log_terrain->debug("region bytes rejected: {} ({} bytes)", c_str(result), bytes.size());
        return result;
    }
    const std::span<float> heights = out.get_heights();
    for (std::size_t i = 0; i < heights.size(); ++i) {
        heights[i] = std::bit_cast<float>(get_u32(bytes, region_bytes_header_size + (4 * i)));
    }
    return result;
}

}
