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

// The byte form of a region's surface map (doc/erhe/terrain.md "Surface byte form"): a 12 byte header, then
// base, overlay, blend and flags of each sample.
static constexpr std::uint32_t surface_bytes_magic       = 0x46535245u; // "ERSF" little endian
static constexpr std::uint32_t surface_bytes_version     = 1;
static constexpr std::size_t   surface_bytes_header_size = 12;

enum class Surface_read_result : unsigned int
{
    ok = 0,
    truncated,           // shorter than the header or the samples
    bad_magic,
    unsupported_version,
    size_mismatch,       // the header's region size is not the expected one
    trailing_bytes,
    entry_out_of_range,  // a base or overlay entry of 8 or more
    unknown_flags,       // a flag bit other than painted
    unpainted_not_zero,  // an unpainted sample with a non-zero field
    non_canonical        // a painted sample with blend 255, or with overlay == base not matching blend == 0
};

[[nodiscard]] auto c_str(Surface_read_result result) -> const char*;

[[nodiscard]] auto get_surface_byte_size(int region_size) -> std::size_t;

// Clears `out` and writes the byte form of the region's surface map into it.
void write_surface_bytes(const Region& region, std::vector<std::byte>& out);

// Reads a surface map of `expected_region_size` into `out` (of that size); written only when the result is ok.
[[nodiscard]] auto read_surface_bytes(std::span<const std::byte> bytes, int expected_region_size, Region& out) -> Surface_read_result;

// The byte form of a region's texture displacements (doc/erhe/terrain.md "Displacement byte form"): a 12 byte header,
// then u and v of each sample.
static constexpr std::uint32_t displacement_bytes_magic       = 0x56555245u; // "ERUV" little endian
static constexpr std::uint32_t displacement_bytes_version     = 1;
static constexpr std::size_t   displacement_bytes_header_size = 12;

enum class Displacement_read_result : unsigned int
{
    ok = 0,
    truncated,             // shorter than the header or the samples
    bad_magic,
    unsupported_version,
    size_mismatch,         // the header's region size is not the expected one
    trailing_bytes,
    non_finite_displacement
};

[[nodiscard]] auto c_str(Displacement_read_result result) -> const char*;

[[nodiscard]] auto get_displacement_byte_size(int region_size) -> std::size_t;

// Clears `out` and writes the byte form of the region's texture displacements, which it holds (ERHE_VERIFY).
void write_displacement_bytes(const Region& region, std::vector<std::byte>& out);

// Reads displacements of `expected_region_size` into `out` (of that size, holding displacements); written only when
// the result is ok.
[[nodiscard]] auto read_displacement_bytes(std::span<const std::byte> bytes, int expected_region_size, Region& out) -> Displacement_read_result;

// The byte form of a region's walkability layer (doc/erhe/terrain.md "Walkability byte form"): a 12 byte header,
// then one byte per sample.
static constexpr std::uint32_t walkability_bytes_magic       = 0x4b575245u; // "ERWK" little endian
static constexpr std::uint32_t walkability_bytes_version     = 1;
static constexpr std::size_t   walkability_bytes_header_size = 12;

enum class Walkability_read_result : unsigned int
{
    ok = 0,
    truncated,           // shorter than the header or the samples
    bad_magic,
    unsupported_version,
    size_mismatch,       // the header's region size is not the expected one
    trailing_bytes,
    unknown_value        // a byte that is not a Walkability value
};

[[nodiscard]] auto c_str(Walkability_read_result result) -> const char*;

[[nodiscard]] auto get_walkability_byte_size(int region_size) -> std::size_t;

// Clears `out` and writes the byte form of the region's walkability layer into it.
void write_walkability_bytes(const Region& region, std::vector<std::byte>& out);

// Reads a walkability layer of `expected_region_size` into `out` (of that size); written only when the result is ok.
[[nodiscard]] auto read_walkability_bytes(std::span<const std::byte> bytes, int expected_region_size, Region& out) -> Walkability_read_result;

// The byte form of a region's color layer (doc/erhe/terrain.md "Color byte form"): a 12 byte header, then per sample
// red, green, blue and wetness.
static constexpr std::uint32_t color_bytes_magic       = 0x4c435245u; // "ERCL" little endian
static constexpr std::uint32_t color_bytes_version     = 1;
static constexpr std::size_t   color_bytes_header_size = 12;

enum class Color_read_result : unsigned int
{
    ok = 0,
    truncated,           // shorter than the header or the samples
    bad_magic,
    unsupported_version,
    size_mismatch,       // the header's region size is not the expected one
    trailing_bytes
};

[[nodiscard]] auto c_str(Color_read_result result) -> const char*;

[[nodiscard]] auto get_color_byte_size(int region_size) -> std::size_t;

// Clears `out` and writes the byte form of the region's color layer into it.
void write_color_bytes(const Region& region, std::vector<std::byte>& out);

// Reads a color layer of `expected_region_size` into `out` (of that size); written only when the result is ok.
[[nodiscard]] auto read_color_bytes(std::span<const std::byte> bytes, int expected_region_size, Region& out) -> Color_read_result;

}
