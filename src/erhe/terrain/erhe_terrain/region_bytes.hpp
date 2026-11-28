#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace erhe::terrain {

class Region;

// The byte form of a region (doc/erhe/terrain.md "Region byte form"): a 12 byte header, then the heights.
static constexpr std::uint32_t region_bytes_magic        = 0x52545245u; // "ERTR" little endian
static constexpr std::uint32_t region_bytes_version      = 1;
static constexpr std::size_t   region_bytes_header_size  = 12;

enum class Region_read_result : unsigned int
{
    ok = 0,
    truncated,           // shorter than the header or the heights
    bad_magic,
    unsupported_version,
    size_mismatch,       // the header's region size is not the expected one
    trailing_bytes,
    non_finite_height    // a NaN or infinite height
};

[[nodiscard]] auto c_str(Region_read_result result) -> const char*;

[[nodiscard]] auto get_region_byte_size(int region_size) -> std::size_t;

// Clears `out` and writes the region's byte form into it.
void write_region_bytes(const Region& region, std::vector<std::byte>& out);

// Reads a payload of `expected_region_size` into `out` (of that size); `out` is written only when the result is ok.
[[nodiscard]] auto read_region_bytes(std::span<const std::byte> bytes, int expected_region_size, Region& out) -> Region_read_result;

}
