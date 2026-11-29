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

auto c_str(const Surface_read_result result) -> const char*
{
    switch (result) {
        case Surface_read_result::ok:                  return "ok";
        case Surface_read_result::truncated:           return "truncated";
        case Surface_read_result::bad_magic:           return "bad magic";
        case Surface_read_result::unsupported_version: return "unsupported version";
        case Surface_read_result::size_mismatch:       return "region size mismatch";
        case Surface_read_result::trailing_bytes:      return "trailing bytes";
        case Surface_read_result::entry_out_of_range:  return "entry out of range";
        case Surface_read_result::unknown_flags:       return "unknown flags";
        case Surface_read_result::unpainted_not_zero:  return "unpainted sample not zero";
        case Surface_read_result::non_canonical:       return "non-canonical sample";
    }
    return "?";
}

auto get_surface_byte_size(const int region_size) -> std::size_t
{
    const std::size_t sample_count = static_cast<std::size_t>(region_size) * static_cast<std::size_t>(region_size);
    return surface_bytes_header_size + (sample_count * sizeof(Surface_sample));
}

void write_surface_bytes(const Region& region, std::vector<std::byte>& out)
{
    out.clear();
    out.reserve(get_surface_byte_size(region.get_size()));
    put_u32(out, surface_bytes_magic);
    put_u32(out, surface_bytes_version);
    put_u32(out, static_cast<std::uint32_t>(region.get_size()));
    for (const Surface_sample sample : region.get_surface()) {
        out.push_back(static_cast<std::byte>(sample.base));
        out.push_back(static_cast<std::byte>(sample.overlay));
        out.push_back(static_cast<std::byte>(sample.blend));
        out.push_back(static_cast<std::byte>(sample.flags));
    }
}

namespace {

auto get_surface_sample(const std::span<const std::byte> bytes, const std::size_t index) -> Surface_sample
{
    const std::size_t offset = surface_bytes_header_size + (4 * index);
    return Surface_sample{
        .base    = static_cast<std::uint8_t>(bytes[offset + 0]),
        .overlay = static_cast<std::uint8_t>(bytes[offset + 1]),
        .blend   = static_cast<std::uint8_t>(bytes[offset + 2]),
        .flags   = static_cast<std::uint8_t>(bytes[offset + 3])
    };
}

auto check_surface_sample(const Surface_sample sample) -> Surface_read_result
{
    if ((sample.flags & static_cast<std::uint8_t>(~surface_flags_known)) != 0) {
        return Surface_read_result::unknown_flags;
    }
    if (!sample.is_painted()) {
        return (sample == Surface_sample{}) ? Surface_read_result::ok : Surface_read_result::unpainted_not_zero;
    }
    if ((sample.base >= surface_entry_count) || (sample.overlay >= surface_entry_count)) {
        return Surface_read_result::entry_out_of_range;
    }
    return is_canonical_surface_sample(sample) ? Surface_read_result::ok : Surface_read_result::non_canonical;
}

}

auto read_surface_bytes(const std::span<const std::byte> bytes, const int expected_region_size, Region& out) -> Surface_read_result
{
    ERHE_VERIFY(out.get_size() == expected_region_size);
    Surface_read_result result = Surface_read_result::ok;
    if (bytes.size() < surface_bytes_header_size) {
        result = Surface_read_result::truncated;
    } else if (get_u32(bytes, 0) != surface_bytes_magic) {
        result = Surface_read_result::bad_magic;
    } else if (get_u32(bytes, 4) != surface_bytes_version) {
        result = Surface_read_result::unsupported_version;
    } else if (get_u32(bytes, 8) != static_cast<std::uint32_t>(expected_region_size)) {
        result = Surface_read_result::size_mismatch;
    } else if (bytes.size() < get_surface_byte_size(expected_region_size)) {
        result = Surface_read_result::truncated;
    } else if (bytes.size() > get_surface_byte_size(expected_region_size)) {
        result = Surface_read_result::trailing_bytes;
    } else {
        const std::size_t sample_count = out.get_surface().size();
        for (std::size_t i = 0; (i < sample_count) && (result == Surface_read_result::ok); ++i) {
            result = check_surface_sample(get_surface_sample(bytes, i));
        }
    }
    if (result != Surface_read_result::ok) {
        log_terrain->debug("surface bytes rejected: {} ({} bytes)", c_str(result), bytes.size());
        return result;
    }
    const int size = out.get_size();
    for (int j = 0; j < size; ++j) {
        for (int i = 0; i < size; ++i) {
            const std::size_t index = (static_cast<std::size_t>(j) * static_cast<std::size_t>(size)) + static_cast<std::size_t>(i);
            out.set_surface_sample(i, j, get_surface_sample(bytes, index));
        }
    }
    return result;
}

auto c_str(const Displacement_read_result result) -> const char*
{
    switch (result) {
        case Displacement_read_result::ok:                      return "ok";
        case Displacement_read_result::truncated:               return "truncated";
        case Displacement_read_result::bad_magic:               return "bad magic";
        case Displacement_read_result::unsupported_version:     return "unsupported version";
        case Displacement_read_result::size_mismatch:           return "region size mismatch";
        case Displacement_read_result::trailing_bytes:          return "trailing bytes";
        case Displacement_read_result::non_finite_displacement: return "non-finite displacement";
    }
    return "?";
}

auto get_displacement_byte_size(const int region_size) -> std::size_t
{
    const std::size_t sample_count = static_cast<std::size_t>(region_size) * static_cast<std::size_t>(region_size);
    return displacement_bytes_header_size + (sample_count * 2 * sizeof(float));
}

void write_displacement_bytes(const Region& region, std::vector<std::byte>& out)
{
    ERHE_VERIFY(region.has_texture_displacements());
    out.clear();
    out.reserve(get_displacement_byte_size(region.get_size()));
    put_u32(out, displacement_bytes_magic);
    put_u32(out, displacement_bytes_version);
    put_u32(out, static_cast<std::uint32_t>(region.get_size()));
    for (const glm::vec2 displacement : region.get_texture_displacements()) {
        put_u32(out, std::bit_cast<std::uint32_t>(displacement.x));
        put_u32(out, std::bit_cast<std::uint32_t>(displacement.y));
    }
}

auto read_displacement_bytes(const std::span<const std::byte> bytes, const int expected_region_size, Region& out) -> Displacement_read_result
{
    ERHE_VERIFY(out.get_size() == expected_region_size);
    ERHE_VERIFY(out.has_texture_displacements());
    const std::size_t value_count = 2 * out.get_texture_displacements().size();
    Displacement_read_result result = Displacement_read_result::ok;
    if (bytes.size() < displacement_bytes_header_size) {
        result = Displacement_read_result::truncated;
    } else if (get_u32(bytes, 0) != displacement_bytes_magic) {
        result = Displacement_read_result::bad_magic;
    } else if (get_u32(bytes, 4) != displacement_bytes_version) {
        result = Displacement_read_result::unsupported_version;
    } else if (get_u32(bytes, 8) != static_cast<std::uint32_t>(expected_region_size)) {
        result = Displacement_read_result::size_mismatch;
    } else if (bytes.size() < get_displacement_byte_size(expected_region_size)) {
        result = Displacement_read_result::truncated;
    } else if (bytes.size() > get_displacement_byte_size(expected_region_size)) {
        result = Displacement_read_result::trailing_bytes;
    } else {
        for (std::size_t i = 0; i < value_count; ++i) {
            if (!std::isfinite(std::bit_cast<float>(get_u32(bytes, displacement_bytes_header_size + (4 * i))))) {
                result = Displacement_read_result::non_finite_displacement;
                break;
            }
        }
    }
    if (result != Displacement_read_result::ok) {
        log_terrain->debug("displacement bytes rejected: {} ({} bytes)", c_str(result), bytes.size());
        return result;
    }
    const std::span<glm::vec2> displacements = out.get_texture_displacements();
    for (std::size_t i = 0; i < displacements.size(); ++i) {
        const std::size_t offset = displacement_bytes_header_size + (8 * i);
        displacements[i] = glm::vec2{std::bit_cast<float>(get_u32(bytes, offset)), std::bit_cast<float>(get_u32(bytes, offset + 4))};
    }
    return result;
}


auto c_str(const Walkability_read_result result) -> const char*
{
    switch (result) {
        case Walkability_read_result::ok:                  return "ok";
        case Walkability_read_result::truncated:           return "truncated";
        case Walkability_read_result::bad_magic:           return "bad magic";
        case Walkability_read_result::unsupported_version: return "unsupported version";
        case Walkability_read_result::size_mismatch:       return "region size mismatch";
        case Walkability_read_result::trailing_bytes:      return "trailing bytes";
        case Walkability_read_result::unknown_value:       return "unknown walkability value";
    }
    return "?";
}

auto get_walkability_byte_size(const int region_size) -> std::size_t
{
    const std::size_t sample_count = static_cast<std::size_t>(region_size) * static_cast<std::size_t>(region_size);
    return walkability_bytes_header_size + sample_count;
}

void write_walkability_bytes(const Region& region, std::vector<std::byte>& out)
{
    out.clear();
    out.reserve(get_walkability_byte_size(region.get_size()));
    put_u32(out, walkability_bytes_magic);
    put_u32(out, walkability_bytes_version);
    put_u32(out, static_cast<std::uint32_t>(region.get_size()));
    for (const Walkability value : region.get_walkability()) {
        out.push_back(static_cast<std::byte>(value));
    }
}

auto read_walkability_bytes(const std::span<const std::byte> bytes, const int expected_region_size, Region& out) -> Walkability_read_result
{
    ERHE_VERIFY(out.get_size() == expected_region_size);
    Walkability_read_result result = Walkability_read_result::ok;
    if (bytes.size() < walkability_bytes_header_size) {
        result = Walkability_read_result::truncated;
    } else if (get_u32(bytes, 0) != walkability_bytes_magic) {
        result = Walkability_read_result::bad_magic;
    } else if (get_u32(bytes, 4) != walkability_bytes_version) {
        result = Walkability_read_result::unsupported_version;
    } else if (get_u32(bytes, 8) != static_cast<std::uint32_t>(expected_region_size)) {
        result = Walkability_read_result::size_mismatch;
    } else if (bytes.size() < get_walkability_byte_size(expected_region_size)) {
        result = Walkability_read_result::truncated;
    } else if (bytes.size() > get_walkability_byte_size(expected_region_size)) {
        result = Walkability_read_result::trailing_bytes;
    } else {
        const std::size_t sample_count = out.get_walkability().size();
        for (std::size_t i = 0; i < sample_count; ++i) {
            if (!is_valid_walkability(static_cast<Walkability>(bytes[walkability_bytes_header_size + i]))) {
                result = Walkability_read_result::unknown_value;
                break;
            }
        }
    }
    if (result != Walkability_read_result::ok) {
        log_terrain->debug("walkability bytes rejected: {} ({} bytes)", c_str(result), bytes.size());
        return result;
    }
    const int size = out.get_size();
    for (int j = 0; j < size; ++j) {
        for (int i = 0; i < size; ++i) {
            const std::size_t index = (static_cast<std::size_t>(j) * static_cast<std::size_t>(size)) + static_cast<std::size_t>(i);
            out.set_walkability_sample(i, j, static_cast<Walkability>(bytes[walkability_bytes_header_size + index]));
        }
    }
    return result;
}

auto c_str(const Color_read_result result) -> const char*
{
    switch (result) {
        case Color_read_result::ok:                  return "ok";
        case Color_read_result::truncated:           return "truncated";
        case Color_read_result::bad_magic:           return "bad magic";
        case Color_read_result::unsupported_version: return "unsupported version";
        case Color_read_result::size_mismatch:       return "region size mismatch";
        case Color_read_result::trailing_bytes:      return "trailing bytes";
    }
    return "?";
}

auto get_color_byte_size(const int region_size) -> std::size_t
{
    const std::size_t sample_count = static_cast<std::size_t>(region_size) * static_cast<std::size_t>(region_size);
    return color_bytes_header_size + (4 * sample_count);
}

void write_color_bytes(const Region& region, std::vector<std::byte>& out)
{
    out.clear();
    out.reserve(get_color_byte_size(region.get_size()));
    put_u32(out, color_bytes_magic);
    put_u32(out, color_bytes_version);
    put_u32(out, static_cast<std::uint32_t>(region.get_size()));
    for (const Color_sample sample : region.get_color()) {
        out.push_back(static_cast<std::byte>(sample.tint.r));
        out.push_back(static_cast<std::byte>(sample.tint.g));
        out.push_back(static_cast<std::byte>(sample.tint.b));
        out.push_back(static_cast<std::byte>(sample.wetness));
    }
}

auto read_color_bytes(const std::span<const std::byte> bytes, const int expected_region_size, Region& out) -> Color_read_result
{
    ERHE_VERIFY(out.get_size() == expected_region_size);
    Color_read_result result = Color_read_result::ok;
    if (bytes.size() < color_bytes_header_size) {
        result = Color_read_result::truncated;
    } else if (get_u32(bytes, 0) != color_bytes_magic) {
        result = Color_read_result::bad_magic;
    } else if (get_u32(bytes, 4) != color_bytes_version) {
        result = Color_read_result::unsupported_version;
    } else if (get_u32(bytes, 8) != static_cast<std::uint32_t>(expected_region_size)) {
        result = Color_read_result::size_mismatch;
    } else if (bytes.size() < get_color_byte_size(expected_region_size)) {
        result = Color_read_result::truncated;
    } else if (bytes.size() > get_color_byte_size(expected_region_size)) {
        result = Color_read_result::trailing_bytes;
    }
    if (result != Color_read_result::ok) {
        log_terrain->debug("color bytes rejected: {} ({} bytes)", c_str(result), bytes.size());
        return result;
    }
    const int size = out.get_size();
    for (int j = 0; j < size; ++j) {
        for (int i = 0; i < size; ++i) {
            const std::size_t offset = color_bytes_header_size + (4 * ((static_cast<std::size_t>(j) * static_cast<std::size_t>(size)) + static_cast<std::size_t>(i)));
            const Color_sample sample{
                .tint = glm::u8vec3{
                    static_cast<std::uint8_t>(bytes[offset]),
                    static_cast<std::uint8_t>(bytes[offset + 1]),
                    static_cast<std::uint8_t>(bytes[offset + 2])
                },
                .wetness = static_cast<std::uint8_t>(bytes[offset + 3])
            };
            out.set_color_sample(i, j, sample);
        }
    }
    return result;
}

}
