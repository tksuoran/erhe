#include "erhe_dataformat/dataformat.hpp"
#include "erhe_verify/verify.hpp"

#include <glm/gtc/packing.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <optional>
#include <utility>

namespace erhe::dataformat {

auto srgb_to_linear(const float cs) -> float
{
    const float cs_clamped = std::min(std::max(0.0f, cs), 1.0f);
    return
        (cs_clamped <= 0.04045f)
            ? cs_clamped / 12.92f
            : std::pow(
                (cs_clamped + 0.055f) / 1.055f,
                2.4f
            );
}

auto linear_rgb_to_srgb(const float cl) -> float
{
    float res;
    if (cl > 1.0f) {
        res = 1.0f;
    } else if (cl < 0.0) {
        res = 0.0f;
    } else if (cl < 0.0031308f) {
        res = 12.92f * cl;
    } else {
        res = 1.055f * std::pow(cl, 0.41666f) - 0.055f;
    }
    return res;
}

auto float_to_snorm16(const float v) -> int16_t
{
    float a = (v >= 0.0f) ? (v * 32767.0f + 0.5f) : (v * 32767.0f - 0.5f);
    if (a < -32768.0f) {
        a = -32768.0f;
    }
    if (a > 32767.0f) {
        a = 32767.0f;
    }
    return static_cast<int16_t>(a);
}

auto snorm16_to_float(const int16_t v) -> float
{
    return std::max(static_cast<float>(v) / 32767.0f, -1.0f);
}

auto float_to_snorm8(const float v) -> int8_t
{
    float a = (v >= 0.0f) ? (v * 127.0f + 0.5f) : (v * 127.0f - 0.5f);
    if (a < -128.0f) {
        a = -128.0f;
    }
    if (a > 127.0f) {
        a = 127.0f;
    }
    return static_cast<int8_t>(a);
}

auto snorm8_to_float(const int8_t v) -> float
{
    return std::max(static_cast<float>(v) / 127.0f, -1.0f);
}

auto float_to_unorm16(const float v) -> uint16_t
{
    float a = 65535.0f * v + 0.5f;
    if (a < 0.0f) {
        a = 0.0f;
    }
    if (a > 65535.0f) {
        a = 65535.0f;
    }
    return static_cast<uint16_t>(a);
}

auto unorm16_to_float(const uint16_t v) -> float
{
    return static_cast<float>(v) / 65535.0f;
}

auto float_to_unorm8(const float v) -> uint8_t
{
    float a = 255.0f * v + 0.5f;
    if (a < 0.0f) {
        a = 0.0f;
    }
    if (a > 255.0f) {
        a = 255.0f;
    }
    return static_cast<uint8_t>(a);
}

auto unorm8_to_float(const uint8_t v) -> float
{
    return static_cast<float>(v) / 255.0f;
}

auto pack_unorm2x16(const float x, const float y) -> uint32_t
{
    ERHE_VERIFY(x >= 0.0f);
    ERHE_VERIFY(y >= 0.0f);
    ERHE_VERIFY(x <= 1.0f);
    ERHE_VERIFY(y <= 1.0f);
    const uint32_t lo     = static_cast<uint32_t>(float_to_unorm16(x)) & 0xffffu;
    const uint32_t hi     = static_cast<uint32_t>(float_to_unorm16(y)) & 0xffffu;
    const uint32_t result = lo | (hi << 16);
    return result;
}

auto pack_unorm4x8(const float x, const float y, const float z, const float w) -> uint32_t
{
    ERHE_VERIFY(x >= 0.0f);
    ERHE_VERIFY(y >= 0.0f);
    ERHE_VERIFY(z >= 0.0f);
    ERHE_VERIFY(w >= 0.0f);
    ERHE_VERIFY(x <= 1.0f);
    ERHE_VERIFY(y <= 1.0f);
    ERHE_VERIFY(z <= 1.0f);
    ERHE_VERIFY(w <= 1.0f);
    const uint32_t x_ = static_cast<uint32_t>(float_to_unorm8(x)) & 0xffu;
    const uint32_t y_ = static_cast<uint32_t>(float_to_unorm8(y)) & 0xffu;
    const uint32_t z_ = static_cast<uint32_t>(float_to_unorm8(z)) & 0xffu;
    const uint32_t w_ = static_cast<uint32_t>(float_to_unorm8(w)) & 0xffu;
    const uint32_t result =
        (x_      ) |
        (y_ <<  8) |
        (z_ << 16) |
        (w_ << 24);
    return result;
}

auto pack_snorm2x16(const float x, const float y) -> uint32_t
{
    ERHE_VERIFY(x >= -1.0f);
    ERHE_VERIFY(y >= -1.0f);
    ERHE_VERIFY(x <= 1.0f);
    ERHE_VERIFY(y <= 1.0f);
    const uint32_t lo     = static_cast<uint32_t>(float_to_snorm16(x)) & 0xffffu;
    const uint32_t hi     = static_cast<uint32_t>(float_to_snorm16(y)) & 0xffffu;
    const uint32_t result = lo | (hi << 16);
    return result;
}

auto pack_snorm4x8(const float x, const float y, const float z, const float w) -> uint32_t
{
    ERHE_VERIFY(x >= -1.0f);
    ERHE_VERIFY(y >= -1.0f);
    ERHE_VERIFY(z >= -1.0f);
    ERHE_VERIFY(w >= -1.0f);
    ERHE_VERIFY(x <= 1.0f);
    ERHE_VERIFY(y <= 1.0f);
    ERHE_VERIFY(z <= 1.0f);
    ERHE_VERIFY(w <= 1.0f);
    const uint32_t x_ = static_cast<uint32_t>(float_to_snorm8(x)) & 0xffu;
    const uint32_t y_ = static_cast<uint32_t>(float_to_snorm8(y)) & 0xffu;
    const uint32_t z_ = static_cast<uint32_t>(float_to_snorm8(z)) & 0xffu;
    const uint32_t w_ = static_cast<uint32_t>(float_to_snorm8(w)) & 0xffu;
    const uint32_t result =
        (x_      ) |
        (y_ <<  8) |
        (z_ << 16) |
        (w_ << 24);
    return result;
}

auto pack_int2x16(const int x, const int y) -> uint32_t
{
    const uint32_t x_ = static_cast<uint32_t>(x) & 0xffffu;
    const uint32_t y_ = static_cast<uint32_t>(y) & 0xffffu;
    const uint32_t result =
        (x_      ) |
        (y_ << 16);
    return result;
}

auto c_str(const Format format) -> const char*
{
    switch (format) {
        case Format::format_8_scalar_srgb:            return "format_8_scalar_srgb";
        case Format::format_8_scalar_unorm:           return "format_8_scalar_unorm";
        case Format::format_8_scalar_snorm:           return "format_8_scalar_snorm";
        case Format::format_8_scalar_uscaled:         return "format_8_scalar_uscaled";
        case Format::format_8_scalar_sscaled:         return "format_8_scalar_sscaled";
        case Format::format_8_scalar_uint:            return "format_8_scalar_uint";
        case Format::format_8_scalar_sint:            return "format_8_scalar_sint";
        case Format::format_8_vec2_srgb:              return "format_8_vec2_srgb";
        case Format::format_8_vec2_unorm:             return "format_8_vec2_unorm";
        case Format::format_8_vec2_snorm:             return "format_8_vec2_snorm";
        case Format::format_8_vec2_uscaled:           return "format_8_vec2_uscaled";
        case Format::format_8_vec2_sscaled:           return "format_8_vec2_sscaled";
        case Format::format_8_vec2_uint:              return "format_8_vec2_uint";
        case Format::format_8_vec2_sint:              return "format_8_vec2_sint";
        case Format::format_8_vec3_srgb:              return "format_8_vec3_srgb";
        case Format::format_8_vec3_unorm:             return "format_8_vec3_unorm";
        case Format::format_8_vec3_snorm:             return "format_8_vec3_snorm";
        case Format::format_8_vec3_uscaled:           return "format_8_vec3_uscaled";
        case Format::format_8_vec3_sscaled:           return "format_8_vec3_sscaled";
        case Format::format_8_vec3_uint:              return "format_8_vec3_uint";
        case Format::format_8_vec3_sint:              return "format_8_vec3_sint";
        case Format::format_8_vec4_srgb:              return "format_8_vec4_srgb";
        case Format::format_8_vec4_bgra_srgb:         return "format_8_vec4_bgra_srgb";
        case Format::format_8_vec4_bgra_unorm:        return "format_8_vec4_bgra_unorm";
        case Format::format_8_vec4_unorm:             return "format_8_vec4_unorm";
        case Format::format_8_vec4_snorm:             return "format_8_vec4_snorm";
        case Format::format_8_vec4_uscaled:           return "format_8_vec4_uscaled";
        case Format::format_8_vec4_sscaled:           return "format_8_vec4_sscaled";
        case Format::format_8_vec4_uint:              return "format_8_vec4_uint";
        case Format::format_8_vec4_sint:              return "format_8_vec4_sint";
        case Format::format_16_scalar_unorm:          return "format_16_scalar_unorm";
        case Format::format_16_scalar_snorm:          return "format_16_scalar_snorm";
        case Format::format_16_scalar_uscaled:        return "format_16_scalar_uscaled";
        case Format::format_16_scalar_sscaled:        return "format_16_scalar_sscaled";
        case Format::format_16_scalar_uint:           return "format_16_scalar_uint";
        case Format::format_16_scalar_sint:           return "format_16_scalar_sint";
        case Format::format_16_scalar_float:          return "format_16_scalar_float";
        case Format::format_16_vec2_unorm:            return "format_16_vec2_unorm";
        case Format::format_16_vec2_snorm:            return "format_16_vec2_snorm";
        case Format::format_16_vec2_uscaled:          return "format_16_vec2_uscaled";
        case Format::format_16_vec2_sscaled:          return "format_16_vec2_sscaled";
        case Format::format_16_vec2_uint:             return "format_16_vec2_uint";
        case Format::format_16_vec2_sint:             return "format_16_vec2_sint";
        case Format::format_16_vec2_float:            return "format_16_vec2_float";
        case Format::format_16_vec3_unorm:            return "format_16_vec3_unorm";
        case Format::format_16_vec3_snorm:            return "format_16_vec3_snorm";
        case Format::format_16_vec3_uscaled:          return "format_16_vec3_uscaled";
        case Format::format_16_vec3_sscaled:          return "format_16_vec3_sscaled";
        case Format::format_16_vec3_uint:             return "format_16_vec3_uint";
        case Format::format_16_vec3_sint:             return "format_16_vec3_sint";
        case Format::format_16_vec3_float:            return "format_16_vec3_float";
        case Format::format_16_vec4_unorm:            return "format_16_vec4_unorm";
        case Format::format_16_vec4_snorm:            return "format_16_vec4_snorm";
        case Format::format_16_vec4_uscaled:          return "format_16_vec4_uscaled";
        case Format::format_16_vec4_sscaled:          return "format_16_vec4_sscaled";
        case Format::format_16_vec4_uint:             return "format_16_vec4_uint";
        case Format::format_16_vec4_sint:             return "format_16_vec4_sint";
        case Format::format_16_vec4_float:            return "format_16_vec4_float";
        case Format::format_32_scalar_uint:           return "format_32_scalar_uint";
        case Format::format_32_scalar_sint:           return "format_32_scalar_sint";
        case Format::format_32_scalar_float:          return "format_32_scalar_float";
        case Format::format_32_vec2_uint:             return "format_32_vec2_uint";
        case Format::format_32_vec2_sint:             return "format_32_vec2_sint";
        case Format::format_32_vec2_float:            return "format_32_vec2_float";
        case Format::format_32_vec3_uint:             return "format_32_vec3_uint";
        case Format::format_32_vec3_sint:             return "format_32_vec3_sint";
        case Format::format_32_vec3_float:            return "format_32_vec3_float";
        case Format::format_32_vec4_uint:             return "format_32_vec4_uint";
        case Format::format_32_vec4_sint:             return "format_32_vec4_sint";
        case Format::format_32_vec4_float:            return "format_32_vec4_float";
        case Format::format_packed1010102_vec4_unorm: return "format_packed1010102_vec4_unorm";
        case Format::format_packed1010102_vec4_bgra_unorm: return "format_packed1010102_vec4_bgra_unorm";
        case Format::format_packed1010102_vec4_snorm: return "format_packed1010102_vec4_snorm";
        case Format::format_packed1010102_vec4_uint:  return "format_packed1010102_vec4_uint";
        case Format::format_packed1010102_vec4_sint:  return "format_packed1010102_vec4_sint";
        case Format::format_packed111110_vec3_unorm:  return "format_packed111110_vec3_unorm";
        case Format::format_bc1_rgb_unorm:            return "format_bc1_rgb_unorm";
        case Format::format_bc1_rgb_srgb:             return "format_bc1_rgb_srgb";
        case Format::format_bc1_rgba_unorm:           return "format_bc1_rgba_unorm";
        case Format::format_bc1_rgba_srgb:            return "format_bc1_rgba_srgb";
        case Format::format_bc2_unorm:                return "format_bc2_unorm";
        case Format::format_bc2_srgb:                 return "format_bc2_srgb";
        case Format::format_bc3_unorm:                return "format_bc3_unorm";
        case Format::format_bc3_srgb:                 return "format_bc3_srgb";
        case Format::format_bc4_unorm:                return "format_bc4_unorm";
        case Format::format_bc4_snorm:                return "format_bc4_snorm";
        case Format::format_bc5_unorm:                return "format_bc5_unorm";
        case Format::format_bc5_snorm:                return "format_bc5_snorm";
        case Format::format_bc6h_ufloat:              return "format_bc6h_ufloat";
        case Format::format_bc6h_sfloat:              return "format_bc6h_sfloat";
        case Format::format_bc7_unorm:                return "format_bc7_unorm";
        case Format::format_bc7_srgb:                 return "format_bc7_srgb";
        case Format::format_astc_4x4_unorm:           return "format_astc_4x4_unorm";
        case Format::format_astc_4x4_srgb:            return "format_astc_4x4_srgb";
        case Format::format_d16_unorm:                return "format_d16_unorm";
        case Format::format_x8_d24_unorm_pack32:      return "format_x8_d24_unorm_pack32";
        case Format::format_d32_sfloat:               return "format_d32_sfloat";
        case Format::format_s8_uint:                  return "format_s8_uint";
        case Format::format_d24_unorm_s8_uint:        return "format_d24_unorm_s8_uint";
        case Format::format_d32_sfloat_s8_uint:       return "format_d32_sfloat_s8_uint";

        default:                                      return "?";
    }
}

auto get_format_kind(const Format format) -> Format_kind
{
    switch (format) {
        case Format::format_8_scalar_srgb:            return Format_kind::format_kind_float;
        case Format::format_8_scalar_unorm:           return Format_kind::format_kind_float;
        case Format::format_8_scalar_snorm:           return Format_kind::format_kind_float;
        case Format::format_8_scalar_uscaled:         return Format_kind::format_kind_float;
        case Format::format_8_scalar_sscaled:         return Format_kind::format_kind_float;
        case Format::format_8_scalar_uint:            return Format_kind::format_kind_unsigned_integer;
        case Format::format_8_scalar_sint:            return Format_kind::format_kind_signed_integer;
        case Format::format_8_vec2_srgb:              return Format_kind::format_kind_float;
        case Format::format_8_vec2_unorm:             return Format_kind::format_kind_float;
        case Format::format_8_vec2_snorm:             return Format_kind::format_kind_float;
        case Format::format_8_vec2_uscaled:           return Format_kind::format_kind_float;
        case Format::format_8_vec2_sscaled:           return Format_kind::format_kind_float;
        case Format::format_8_vec2_uint:              return Format_kind::format_kind_unsigned_integer;
        case Format::format_8_vec2_sint:              return Format_kind::format_kind_signed_integer;
        case Format::format_8_vec3_srgb:              return Format_kind::format_kind_float;
        case Format::format_8_vec3_unorm:             return Format_kind::format_kind_float;
        case Format::format_8_vec3_snorm:             return Format_kind::format_kind_float;
        case Format::format_8_vec3_uscaled:           return Format_kind::format_kind_float;
        case Format::format_8_vec3_sscaled:           return Format_kind::format_kind_float;
        case Format::format_8_vec3_uint:              return Format_kind::format_kind_unsigned_integer;
        case Format::format_8_vec3_sint:              return Format_kind::format_kind_signed_integer;
        case Format::format_8_vec4_srgb:              return Format_kind::format_kind_float;
        case Format::format_8_vec4_bgra_srgb:         return Format_kind::format_kind_float;
        case Format::format_8_vec4_bgra_unorm:        return Format_kind::format_kind_float;
        case Format::format_8_vec4_unorm:             return Format_kind::format_kind_float;
        case Format::format_8_vec4_snorm:             return Format_kind::format_kind_float;
        case Format::format_8_vec4_uscaled:           return Format_kind::format_kind_float;
        case Format::format_8_vec4_sscaled:           return Format_kind::format_kind_float;
        case Format::format_8_vec4_uint:              return Format_kind::format_kind_unsigned_integer;
        case Format::format_8_vec4_sint:              return Format_kind::format_kind_signed_integer;
        case Format::format_16_scalar_unorm:          return Format_kind::format_kind_float;
        case Format::format_16_scalar_snorm:          return Format_kind::format_kind_float;
        case Format::format_16_scalar_uscaled:        return Format_kind::format_kind_float;
        case Format::format_16_scalar_sscaled:        return Format_kind::format_kind_float;
        case Format::format_16_scalar_uint:           return Format_kind::format_kind_unsigned_integer;
        case Format::format_16_scalar_sint:           return Format_kind::format_kind_signed_integer;
        case Format::format_16_scalar_float:          return Format_kind::format_kind_float;
        case Format::format_16_vec2_unorm:            return Format_kind::format_kind_float;
        case Format::format_16_vec2_snorm:            return Format_kind::format_kind_float;
        case Format::format_16_vec2_uscaled:          return Format_kind::format_kind_float;
        case Format::format_16_vec2_sscaled:          return Format_kind::format_kind_float;
        case Format::format_16_vec2_uint:             return Format_kind::format_kind_unsigned_integer;
        case Format::format_16_vec2_sint:             return Format_kind::format_kind_signed_integer;
        case Format::format_16_vec2_float:            return Format_kind::format_kind_float;
        case Format::format_16_vec3_unorm:            return Format_kind::format_kind_float;
        case Format::format_16_vec3_snorm:            return Format_kind::format_kind_float;
        case Format::format_16_vec3_uscaled:          return Format_kind::format_kind_float;
        case Format::format_16_vec3_sscaled:          return Format_kind::format_kind_float;
        case Format::format_16_vec3_uint:             return Format_kind::format_kind_unsigned_integer;
        case Format::format_16_vec3_sint:             return Format_kind::format_kind_signed_integer;
        case Format::format_16_vec3_float:            return Format_kind::format_kind_float;
        case Format::format_16_vec4_unorm:            return Format_kind::format_kind_float;
        case Format::format_16_vec4_snorm:            return Format_kind::format_kind_float;
        case Format::format_16_vec4_uscaled:          return Format_kind::format_kind_float;
        case Format::format_16_vec4_sscaled:          return Format_kind::format_kind_float;
        case Format::format_16_vec4_uint:             return Format_kind::format_kind_unsigned_integer;
        case Format::format_16_vec4_sint:             return Format_kind::format_kind_signed_integer;
        case Format::format_16_vec4_float:            return Format_kind::format_kind_float;
        case Format::format_32_scalar_uint:           return Format_kind::format_kind_unsigned_integer;
        case Format::format_32_scalar_sint:           return Format_kind::format_kind_signed_integer;
        case Format::format_32_scalar_float:          return Format_kind::format_kind_float;
        case Format::format_32_vec2_uint:             return Format_kind::format_kind_unsigned_integer;
        case Format::format_32_vec2_sint:             return Format_kind::format_kind_signed_integer;
        case Format::format_32_vec2_float:            return Format_kind::format_kind_float;
        case Format::format_32_vec3_uint:             return Format_kind::format_kind_unsigned_integer;
        case Format::format_32_vec3_sint:             return Format_kind::format_kind_signed_integer;
        case Format::format_32_vec3_float:            return Format_kind::format_kind_float;
        case Format::format_32_vec4_uint:             return Format_kind::format_kind_unsigned_integer;
        case Format::format_32_vec4_sint:             return Format_kind::format_kind_signed_integer;
        case Format::format_32_vec4_float:            return Format_kind::format_kind_float;
        case Format::format_packed1010102_vec4_unorm: return Format_kind::format_kind_float;
        case Format::format_packed1010102_vec4_bgra_unorm: return Format_kind::format_kind_float;
        case Format::format_packed1010102_vec4_snorm: return Format_kind::format_kind_float;
        case Format::format_packed1010102_vec4_uint:  return Format_kind::format_kind_unsigned_integer;
        case Format::format_packed1010102_vec4_sint:  return Format_kind::format_kind_signed_integer;
        case Format::format_packed111110_vec3_unorm:  return Format_kind::format_kind_float;

        case Format::format_bc1_rgb_unorm:            return Format_kind::format_kind_float;
        case Format::format_bc1_rgb_srgb:             return Format_kind::format_kind_float;
        case Format::format_bc1_rgba_unorm:           return Format_kind::format_kind_float;
        case Format::format_bc1_rgba_srgb:            return Format_kind::format_kind_float;
        case Format::format_bc2_unorm:                return Format_kind::format_kind_float;
        case Format::format_bc2_srgb:                 return Format_kind::format_kind_float;
        case Format::format_bc3_unorm:                return Format_kind::format_kind_float;
        case Format::format_bc3_srgb:                 return Format_kind::format_kind_float;
        case Format::format_bc4_unorm:                return Format_kind::format_kind_float;
        case Format::format_bc4_snorm:                return Format_kind::format_kind_float;
        case Format::format_bc5_unorm:                return Format_kind::format_kind_float;
        case Format::format_bc5_snorm:                return Format_kind::format_kind_float;
        case Format::format_bc6h_ufloat:              return Format_kind::format_kind_float;
        case Format::format_bc6h_sfloat:              return Format_kind::format_kind_float;
        case Format::format_bc7_unorm:                return Format_kind::format_kind_float;
        case Format::format_bc7_srgb:                 return Format_kind::format_kind_float;
        case Format::format_astc_4x4_unorm:           return Format_kind::format_kind_float;
        case Format::format_astc_4x4_srgb:            return Format_kind::format_kind_float;

        case Format::format_d16_unorm:           return Format_kind::format_kind_depth_stencil;
        case Format::format_x8_d24_unorm_pack32: return Format_kind::format_kind_depth_stencil;
        case Format::format_d32_sfloat:          return Format_kind::format_kind_depth_stencil;
        case Format::format_s8_uint:             return Format_kind::format_kind_depth_stencil;
        case Format::format_d24_unorm_s8_uint:   return Format_kind::format_kind_depth_stencil;
        case Format::format_d32_sfloat_s8_uint:  return Format_kind::format_kind_depth_stencil;
        default: {
            ERHE_FATAL("Bad format");
        }
    }
}

auto get_component_count(const Format format) -> std::size_t
{
    switch (format) {
        case Format::format_8_scalar_srgb:            return 1;
        case Format::format_8_scalar_unorm:           return 1;
        case Format::format_8_scalar_snorm:           return 1;
        case Format::format_8_scalar_uscaled:         return 1;
        case Format::format_8_scalar_sscaled:         return 1;
        case Format::format_8_scalar_uint:            return 1;
        case Format::format_8_scalar_sint:            return 1;
        case Format::format_8_vec2_srgb:              return 2;
        case Format::format_8_vec2_unorm:             return 2;
        case Format::format_8_vec2_snorm:             return 2;
        case Format::format_8_vec2_uscaled:           return 2;
        case Format::format_8_vec2_sscaled:           return 2;
        case Format::format_8_vec2_uint:              return 2;
        case Format::format_8_vec2_sint:              return 2;
        case Format::format_8_vec3_srgb:              return 3;
        case Format::format_8_vec3_unorm:             return 3;
        case Format::format_8_vec3_snorm:             return 3;
        case Format::format_8_vec3_uscaled:           return 3;
        case Format::format_8_vec3_sscaled:           return 3;
        case Format::format_8_vec3_uint:              return 3;
        case Format::format_8_vec3_sint:              return 3;
        case Format::format_8_vec4_srgb:              return 4;
        case Format::format_8_vec4_bgra_srgb:         return 4;
        case Format::format_8_vec4_bgra_unorm:        return 4;
        case Format::format_8_vec4_unorm:             return 4;
        case Format::format_8_vec4_snorm:             return 4;
        case Format::format_8_vec4_uscaled:           return 4;
        case Format::format_8_vec4_sscaled:           return 4;
        case Format::format_8_vec4_uint:              return 4;
        case Format::format_8_vec4_sint:              return 4;
        case Format::format_16_scalar_unorm:          return 1;
        case Format::format_16_scalar_snorm:          return 1;
        case Format::format_16_scalar_uscaled:        return 1;
        case Format::format_16_scalar_sscaled:        return 1;
        case Format::format_16_scalar_uint:           return 1;
        case Format::format_16_scalar_sint:           return 1;
        case Format::format_16_scalar_float:          return 1;
        case Format::format_16_vec2_unorm:            return 2;
        case Format::format_16_vec2_snorm:            return 2;
        case Format::format_16_vec2_uscaled:          return 2;
        case Format::format_16_vec2_sscaled:          return 2;
        case Format::format_16_vec2_uint:             return 2;
        case Format::format_16_vec2_sint:             return 2;
        case Format::format_16_vec2_float:            return 2;
        case Format::format_16_vec3_unorm:            return 3;
        case Format::format_16_vec3_snorm:            return 3;
        case Format::format_16_vec3_uscaled:          return 3;
        case Format::format_16_vec3_sscaled:          return 3;
        case Format::format_16_vec3_uint:             return 3;
        case Format::format_16_vec3_sint:             return 3;
        case Format::format_16_vec3_float:            return 3;
        case Format::format_16_vec4_unorm:            return 4;
        case Format::format_16_vec4_snorm:            return 4;
        case Format::format_16_vec4_uscaled:          return 4;
        case Format::format_16_vec4_sscaled:          return 4;
        case Format::format_16_vec4_uint:             return 4;
        case Format::format_16_vec4_sint:             return 4;
        case Format::format_16_vec4_float:            return 4;
        case Format::format_32_scalar_uint:           return 1;
        case Format::format_32_scalar_sint:           return 1;
        case Format::format_32_scalar_float:          return 1;
        case Format::format_32_vec2_uint:             return 2;
        case Format::format_32_vec2_sint:             return 2;
        case Format::format_32_vec2_float:            return 2;
        case Format::format_32_vec3_uint:             return 3;
        case Format::format_32_vec3_sint:             return 3;
        case Format::format_32_vec3_float:            return 3;
        case Format::format_32_vec4_uint:             return 4;
        case Format::format_32_vec4_sint:             return 4;
        case Format::format_32_vec4_float:            return 4;

        case Format::format_packed1010102_vec4_unorm: return 4;
        case Format::format_packed1010102_vec4_bgra_unorm: return 4;
        case Format::format_packed1010102_vec4_snorm: return 4;
        case Format::format_packed1010102_vec4_uint:  return 4;
        case Format::format_packed1010102_vec4_sint:  return 4;
        case Format::format_packed111110_vec3_unorm:  return 3;

        case Format::format_bc1_rgb_unorm:            return 3;
        case Format::format_bc1_rgb_srgb:             return 3;
        case Format::format_bc1_rgba_unorm:           return 4;
        case Format::format_bc1_rgba_srgb:            return 4;
        case Format::format_bc2_unorm:                return 4;
        case Format::format_bc2_srgb:                 return 4;
        case Format::format_bc3_unorm:                return 4;
        case Format::format_bc3_srgb:                 return 4;
        case Format::format_bc4_unorm:                return 1;
        case Format::format_bc4_snorm:                return 1;
        case Format::format_bc5_unorm:                return 2;
        case Format::format_bc5_snorm:                return 2;
        case Format::format_bc6h_ufloat:              return 3;
        case Format::format_bc6h_sfloat:              return 3;
        case Format::format_bc7_unorm:                return 4;
        case Format::format_bc7_srgb:                 return 4;
        case Format::format_astc_4x4_unorm:           return 4;
        case Format::format_astc_4x4_srgb:            return 4;

        case Format::format_d16_unorm:           return 1;
        case Format::format_x8_d24_unorm_pack32: return 1;
        case Format::format_d32_sfloat:          return 1;
        case Format::format_s8_uint:             return 1;
        case Format::format_d24_unorm_s8_uint:   return 2;
        case Format::format_d32_sfloat_s8_uint:  return 2;

        default: {
            ERHE_FATAL("Bad format");
        }
    }
}

auto get_component_byte_size(const Format format) -> std::size_t
{
    switch (format) {
        case Format::format_8_scalar_srgb:            return 1;
        case Format::format_8_scalar_unorm:           return 1;
        case Format::format_8_scalar_snorm:           return 1;
        case Format::format_8_scalar_uscaled:         return 1;
        case Format::format_8_scalar_sscaled:         return 1;
        case Format::format_8_scalar_uint:            return 1;
        case Format::format_8_scalar_sint:            return 1;
        case Format::format_8_vec2_srgb:              return 1;
        case Format::format_8_vec2_unorm:             return 1;
        case Format::format_8_vec2_snorm:             return 1;
        case Format::format_8_vec2_uscaled:           return 1;
        case Format::format_8_vec2_sscaled:           return 1;
        case Format::format_8_vec2_uint:              return 1;
        case Format::format_8_vec2_sint:              return 1;
        case Format::format_8_vec3_srgb:              return 1;
        case Format::format_8_vec3_unorm:             return 1;
        case Format::format_8_vec3_snorm:             return 1;
        case Format::format_8_vec3_uscaled:           return 1;
        case Format::format_8_vec3_sscaled:           return 1;
        case Format::format_8_vec3_uint:              return 1;
        case Format::format_8_vec3_sint:              return 1;
        case Format::format_8_vec4_srgb:              return 1;
        case Format::format_8_vec4_bgra_srgb:         return 1;
        case Format::format_8_vec4_bgra_unorm:        return 1;
        case Format::format_8_vec4_unorm:             return 1;
        case Format::format_8_vec4_snorm:             return 1;
        case Format::format_8_vec4_uscaled:           return 1;
        case Format::format_8_vec4_sscaled:           return 1;
        case Format::format_8_vec4_uint:              return 1;
        case Format::format_8_vec4_sint:              return 1;
        case Format::format_16_scalar_unorm:          return 2;
        case Format::format_16_scalar_snorm:          return 2;
        case Format::format_16_scalar_uscaled:        return 2;
        case Format::format_16_scalar_sscaled:        return 2;
        case Format::format_16_scalar_uint:           return 2;
        case Format::format_16_scalar_sint:           return 2;
        case Format::format_16_scalar_float:          return 2;
        case Format::format_16_vec2_unorm:            return 2;
        case Format::format_16_vec2_snorm:            return 2;
        case Format::format_16_vec2_uscaled:          return 2;
        case Format::format_16_vec2_sscaled:          return 2;
        case Format::format_16_vec2_uint:             return 2;
        case Format::format_16_vec2_sint:             return 2;
        case Format::format_16_vec2_float:            return 2;
        case Format::format_16_vec3_unorm:            return 2;
        case Format::format_16_vec3_snorm:            return 2;
        case Format::format_16_vec3_uscaled:          return 2;
        case Format::format_16_vec3_sscaled:          return 2;
        case Format::format_16_vec3_uint:             return 2;
        case Format::format_16_vec3_sint:             return 2;
        case Format::format_16_vec3_float:            return 2;
        case Format::format_16_vec4_unorm:            return 2;
        case Format::format_16_vec4_snorm:            return 2;
        case Format::format_16_vec4_uscaled:          return 2;
        case Format::format_16_vec4_sscaled:          return 2;
        case Format::format_16_vec4_uint:             return 2;
        case Format::format_16_vec4_sint:             return 2;
        case Format::format_16_vec4_float:            return 2;
        case Format::format_32_scalar_uint:           return 4;
        case Format::format_32_scalar_sint:           return 4;
        case Format::format_32_scalar_float:          return 4;
        case Format::format_32_vec2_uint:             return 4;
        case Format::format_32_vec2_sint:             return 4;
        case Format::format_32_vec2_float:            return 4;
        case Format::format_32_vec3_uint:             return 4;
        case Format::format_32_vec3_sint:             return 4;
        case Format::format_32_vec3_float:            return 4;
        case Format::format_32_vec4_uint:             return 4;
        case Format::format_32_vec4_sint:             return 4;
        case Format::format_32_vec4_float:            return 4;

        case Format::format_packed1010102_vec4_unorm: return 0;
        case Format::format_packed1010102_vec4_bgra_unorm: return 0;
        case Format::format_packed1010102_vec4_snorm: return 0;
        case Format::format_packed1010102_vec4_uint:  return 0;
        case Format::format_packed1010102_vec4_sint:  return 0;
        case Format::format_packed111110_vec3_unorm:  return 0;

        case Format::format_d16_unorm:           return 0;
        case Format::format_x8_d24_unorm_pack32: return 0;
        case Format::format_d32_sfloat:          return 0;
        case Format::format_s8_uint:             return 0;
        case Format::format_d24_unorm_s8_uint:   return 0;
        case Format::format_d32_sfloat_s8_uint:  return 0;

        default: {
            ERHE_FATAL("Bad format");
        }
    }
}

auto is_srgb(const Format format) -> bool
{
    switch (format) {
        case Format::format_8_scalar_srgb:
        case Format::format_8_vec2_srgb:
        case Format::format_8_vec3_srgb:
        case Format::format_8_vec4_srgb:
        case Format::format_8_vec4_bgra_srgb:
        case Format::format_bc1_rgb_srgb:
        case Format::format_bc1_rgba_srgb:
        case Format::format_bc2_srgb:
        case Format::format_bc3_srgb:
        case Format::format_bc7_srgb:
        case Format::format_astc_4x4_srgb: {
            return true;
        }
        default: {
            return false;
        }
    }
}

auto has_color(const Format format) -> bool
{
    switch (format) {
        case Format::format_8_scalar_srgb:            return true;
        case Format::format_8_scalar_unorm:           return true;
        case Format::format_8_scalar_snorm:           return true;
        case Format::format_8_scalar_uscaled:         return true;
        case Format::format_8_scalar_sscaled:         return true;
        case Format::format_8_scalar_uint:            return true;
        case Format::format_8_scalar_sint:            return true;
        case Format::format_8_vec2_srgb:              return true;
        case Format::format_8_vec2_unorm:             return true;
        case Format::format_8_vec2_snorm:             return true;
        case Format::format_8_vec2_uscaled:           return true;
        case Format::format_8_vec2_sscaled:           return true;
        case Format::format_8_vec2_uint:              return true;
        case Format::format_8_vec2_sint:              return true;
        case Format::format_8_vec3_srgb:              return true;
        case Format::format_8_vec3_unorm:             return true;
        case Format::format_8_vec3_snorm:             return true;
        case Format::format_8_vec3_uscaled:           return true;
        case Format::format_8_vec3_sscaled:           return true;
        case Format::format_8_vec3_uint:              return true;
        case Format::format_8_vec3_sint:              return true;
        case Format::format_8_vec4_srgb:              return true;
        case Format::format_8_vec4_bgra_srgb:         return true;
        case Format::format_8_vec4_bgra_unorm:        return true;
        case Format::format_8_vec4_unorm:             return true;
        case Format::format_8_vec4_snorm:             return true;
        case Format::format_8_vec4_uscaled:           return true;
        case Format::format_8_vec4_sscaled:           return true;
        case Format::format_8_vec4_uint:              return true;
        case Format::format_8_vec4_sint:              return true;
        case Format::format_16_scalar_unorm:          return true;
        case Format::format_16_scalar_snorm:          return true;
        case Format::format_16_scalar_uscaled:        return true;
        case Format::format_16_scalar_sscaled:        return true;
        case Format::format_16_scalar_uint:           return true;
        case Format::format_16_scalar_sint:           return true;
        case Format::format_16_scalar_float:          return true;
        case Format::format_16_vec2_unorm:            return true;
        case Format::format_16_vec2_snorm:            return true;
        case Format::format_16_vec2_uscaled:          return true;
        case Format::format_16_vec2_sscaled:          return true;
        case Format::format_16_vec2_uint:             return true;
        case Format::format_16_vec2_sint:             return true;
        case Format::format_16_vec2_float:            return true;
        case Format::format_16_vec3_unorm:            return true;
        case Format::format_16_vec3_snorm:            return true;
        case Format::format_16_vec3_uscaled:          return true;
        case Format::format_16_vec3_sscaled:          return true;
        case Format::format_16_vec3_uint:             return true;
        case Format::format_16_vec3_sint:             return true;
        case Format::format_16_vec3_float:            return true;
        case Format::format_16_vec4_unorm:            return true;
        case Format::format_16_vec4_snorm:            return true;
        case Format::format_16_vec4_uscaled:          return true;
        case Format::format_16_vec4_sscaled:          return true;
        case Format::format_16_vec4_uint:             return true;
        case Format::format_16_vec4_sint:             return true;
        case Format::format_16_vec4_float:            return true;
        case Format::format_32_scalar_uint:           return true;
        case Format::format_32_scalar_sint:           return true;
        case Format::format_32_scalar_float:          return true;
        case Format::format_32_vec2_uint:             return true;
        case Format::format_32_vec2_sint:             return true;
        case Format::format_32_vec2_float:            return true;
        case Format::format_32_vec3_uint:             return true;
        case Format::format_32_vec3_sint:             return true;
        case Format::format_32_vec3_float:            return true;
        case Format::format_32_vec4_uint:             return true;
        case Format::format_32_vec4_sint:             return true;
        case Format::format_32_vec4_float:            return true;

        case Format::format_packed1010102_vec4_unorm: return true;
        case Format::format_packed1010102_vec4_bgra_unorm: return true;
        case Format::format_packed1010102_vec4_snorm: return true;
        case Format::format_packed1010102_vec4_uint:  return true;
        case Format::format_packed1010102_vec4_sint:  return true;
        case Format::format_packed111110_vec3_unorm:  return true;

        case Format::format_bc1_rgb_unorm:            return true;
        case Format::format_bc1_rgb_srgb:             return true;
        case Format::format_bc1_rgba_unorm:           return true;
        case Format::format_bc1_rgba_srgb:            return true;
        case Format::format_bc2_unorm:                return true;
        case Format::format_bc2_srgb:                 return true;
        case Format::format_bc3_unorm:                return true;
        case Format::format_bc3_srgb:                 return true;
        case Format::format_bc4_unorm:                return true;
        case Format::format_bc4_snorm:                return true;
        case Format::format_bc5_unorm:                return true;
        case Format::format_bc5_snorm:                return true;
        case Format::format_bc6h_ufloat:              return true;
        case Format::format_bc6h_sfloat:              return true;
        case Format::format_bc7_unorm:                return true;
        case Format::format_bc7_srgb:                 return true;
        case Format::format_astc_4x4_unorm:           return true;
        case Format::format_astc_4x4_srgb:            return true;

        case Format::format_d16_unorm:           return false;
        case Format::format_x8_d24_unorm_pack32: return false;
        case Format::format_d32_sfloat:          return false;
        case Format::format_s8_uint:             return false;
        case Format::format_d24_unorm_s8_uint:   return false;
        case Format::format_d32_sfloat_s8_uint:  return false;

        default: {
            ERHE_FATAL("Bad format");
        }
    }
}

auto get_format_size_bytes(const Format format) -> std::size_t
{
    switch (format) {
        case Format::format_8_scalar_srgb:            return 1 * 1;
        case Format::format_8_scalar_unorm:           return 1 * 1;
        case Format::format_8_scalar_snorm:           return 1 * 1;
        case Format::format_8_scalar_uscaled:         return 1 * 1;
        case Format::format_8_scalar_sscaled:         return 1 * 1;
        case Format::format_8_scalar_uint:            return 1 * 1;
        case Format::format_8_scalar_sint:            return 1 * 1;
        case Format::format_8_vec2_srgb:              return 2 * 1;
        case Format::format_8_vec2_unorm:             return 2 * 1;
        case Format::format_8_vec2_snorm:             return 2 * 1;
        case Format::format_8_vec2_uscaled:           return 2 * 1;
        case Format::format_8_vec2_sscaled:           return 2 * 1;
        case Format::format_8_vec2_uint:              return 2 * 1;
        case Format::format_8_vec2_sint:              return 2 * 1;
        case Format::format_8_vec3_srgb:              return 3 * 1;
        case Format::format_8_vec3_unorm:             return 3 * 1;
        case Format::format_8_vec3_snorm:             return 3 * 1;
        case Format::format_8_vec3_uscaled:           return 3 * 1;
        case Format::format_8_vec3_sscaled:           return 3 * 1;
        case Format::format_8_vec3_uint:              return 3 * 1;
        case Format::format_8_vec3_sint:              return 3 * 1;
        case Format::format_8_vec4_srgb:              return 4 * 1;
        case Format::format_8_vec4_bgra_srgb:         return 4 * 1;
        case Format::format_8_vec4_bgra_unorm:        return 4 * 1;
        case Format::format_8_vec4_unorm:             return 4 * 1;
        case Format::format_8_vec4_snorm:             return 4 * 1;
        case Format::format_8_vec4_uscaled:           return 4 * 1;
        case Format::format_8_vec4_sscaled:           return 4 * 1;
        case Format::format_8_vec4_uint:              return 4 * 1;
        case Format::format_8_vec4_sint:              return 4 * 1;
        case Format::format_16_scalar_unorm:          return 1 * 2;
        case Format::format_16_scalar_snorm:          return 1 * 2;
        case Format::format_16_scalar_uscaled:        return 1 * 2;
        case Format::format_16_scalar_sscaled:        return 1 * 2;
        case Format::format_16_scalar_uint:           return 1 * 2;
        case Format::format_16_scalar_sint:           return 1 * 2;
        case Format::format_16_scalar_float:          return 1 * 2;
        case Format::format_16_vec2_unorm:            return 2 * 2;
        case Format::format_16_vec2_snorm:            return 2 * 2;
        case Format::format_16_vec2_uscaled:          return 2 * 2;
        case Format::format_16_vec2_sscaled:          return 2 * 2;
        case Format::format_16_vec2_uint:             return 2 * 2;
        case Format::format_16_vec2_sint:             return 2 * 2;
        case Format::format_16_vec2_float:            return 2 * 2;
        case Format::format_16_vec3_unorm:            return 3 * 2;
        case Format::format_16_vec3_snorm:            return 3 * 2;
        case Format::format_16_vec3_uscaled:          return 3 * 2;
        case Format::format_16_vec3_sscaled:          return 3 * 2;
        case Format::format_16_vec3_uint:             return 3 * 2;
        case Format::format_16_vec3_sint:             return 3 * 2;
        case Format::format_16_vec3_float:            return 3 * 2;
        case Format::format_16_vec4_unorm:            return 4 * 2;
        case Format::format_16_vec4_snorm:            return 4 * 2;
        case Format::format_16_vec4_uscaled:          return 4 * 2;
        case Format::format_16_vec4_sscaled:          return 4 * 2;
        case Format::format_16_vec4_uint:             return 4 * 2;
        case Format::format_16_vec4_sint:             return 4 * 2;
        case Format::format_16_vec4_float:            return 4 * 2;
        case Format::format_32_scalar_uint:           return 1 * 4;
        case Format::format_32_scalar_sint:           return 1 * 4;
        case Format::format_32_scalar_float:          return 1 * 4;
        case Format::format_32_vec2_uint:             return 2 * 4;
        case Format::format_32_vec2_sint:             return 2 * 4;
        case Format::format_32_vec2_float:            return 2 * 4;
        case Format::format_32_vec3_uint:             return 3 * 4;
        case Format::format_32_vec3_sint:             return 3 * 4;
        case Format::format_32_vec3_float:            return 3 * 4;
        case Format::format_32_vec4_uint:             return 4 * 4;
        case Format::format_32_vec4_sint:             return 4 * 4;
        case Format::format_32_vec4_float:            return 4 * 4;

        case Format::format_packed1010102_vec4_unorm: return 4;
        case Format::format_packed1010102_vec4_bgra_unorm: return 4;
        case Format::format_packed1010102_vec4_snorm: return 4;
        case Format::format_packed1010102_vec4_uint:  return 4;
        case Format::format_packed1010102_vec4_sint:  return 4;
        case Format::format_packed111110_vec3_unorm:  return 4;

        // Block-compressed formats: size of one 4x4 block, not of one texel
        case Format::format_bc1_rgb_unorm:            return 8;
        case Format::format_bc1_rgb_srgb:             return 8;
        case Format::format_bc1_rgba_unorm:           return 8;
        case Format::format_bc1_rgba_srgb:            return 8;
        case Format::format_bc2_unorm:                return 16;
        case Format::format_bc2_srgb:                 return 16;
        case Format::format_bc3_unorm:                return 16;
        case Format::format_bc3_srgb:                 return 16;
        case Format::format_bc4_unorm:                return 8;
        case Format::format_bc4_snorm:                return 8;
        case Format::format_bc5_unorm:                return 16;
        case Format::format_bc5_snorm:                return 16;
        case Format::format_bc6h_ufloat:              return 16;
        case Format::format_bc6h_sfloat:              return 16;
        case Format::format_bc7_unorm:                return 16;
        case Format::format_bc7_srgb:                 return 16;
        case Format::format_astc_4x4_unorm:           return 16;
        case Format::format_astc_4x4_srgb:            return 16;

        case Format::format_d16_unorm:           return 2;
        case Format::format_x8_d24_unorm_pack32: return 4;
        case Format::format_d32_sfloat:          return 4;
        case Format::format_s8_uint:             return 1;
        case Format::format_d24_unorm_s8_uint:   return 4;
        case Format::format_d32_sfloat_s8_uint:  return 8; // ?

        default: {
            ERHE_FATAL("Bad format");
        }
    }
}

auto is_block_compressed(const Format format) -> bool
{
    switch (format) {
        case Format::format_bc1_rgb_unorm:
        case Format::format_bc1_rgb_srgb:
        case Format::format_bc1_rgba_unorm:
        case Format::format_bc1_rgba_srgb:
        case Format::format_bc2_unorm:
        case Format::format_bc2_srgb:
        case Format::format_bc3_unorm:
        case Format::format_bc3_srgb:
        case Format::format_bc4_unorm:
        case Format::format_bc4_snorm:
        case Format::format_bc5_unorm:
        case Format::format_bc5_snorm:
        case Format::format_bc6h_ufloat:
        case Format::format_bc6h_sfloat:
        case Format::format_bc7_unorm:
        case Format::format_bc7_srgb:
        case Format::format_astc_4x4_unorm:
        case Format::format_astc_4x4_srgb: {
            return true;
        }
        default: {
            return false;
        }
    }
}

auto get_block_extent(const Format format) -> std::size_t
{
    return is_block_compressed(format) ? std::size_t{4} : std::size_t{1};
}

auto get_block_size_bytes(const Format format) -> std::size_t
{
    return get_format_size_bytes(format);
}

auto get_image_level_size_bytes(const Format format, const std::size_t width, const std::size_t height) -> std::size_t
{
    if (is_block_compressed(format)) {
        const std::size_t block_extent = get_block_extent(format);
        const std::size_t block_count_x = (width  + block_extent - 1) / block_extent;
        const std::size_t block_count_y = (height + block_extent - 1) / block_extent;
        return block_count_x * block_count_y * get_block_size_bytes(format);
    }
    return width * height * get_format_size_bytes(format);
}

auto get_mip_chain_byte_count(const Format format, const std::size_t width, const std::size_t height, const std::size_t level_count) -> std::size_t
{
    std::size_t byte_count = 0;
    for (std::size_t level = 0; level < level_count; ++level) {
        const std::size_t level_width  = std::max(std::size_t{1}, width  >> level);
        const std::size_t level_height = std::max(std::size_t{1}, height >> level);
        byte_count += get_image_level_size_bytes(format, level_width, level_height);
    }
    return byte_count;
}

auto get_rgba_size_bytes(const Format format) -> std::size_t
{
    switch (format) {
        case Format::format_8_scalar_srgb:
        case Format::format_8_scalar_unorm:
        case Format::format_8_scalar_snorm:
        case Format::format_8_scalar_uscaled:
        case Format::format_8_scalar_sscaled:
        case Format::format_8_scalar_uint:
        case Format::format_8_scalar_sint:
        case Format::format_8_vec2_srgb:
        case Format::format_8_vec2_unorm:
        case Format::format_8_vec2_snorm:
        case Format::format_8_vec2_uscaled:
        case Format::format_8_vec2_sscaled:
        case Format::format_8_vec2_uint:
        case Format::format_8_vec2_sint:
        case Format::format_8_vec3_srgb:
        case Format::format_8_vec3_unorm:
        case Format::format_8_vec3_snorm:
        case Format::format_8_vec3_uscaled:
        case Format::format_8_vec3_sscaled:
        case Format::format_8_vec3_uint:
        case Format::format_8_vec3_sint:
        case Format::format_8_vec4_srgb:
        case Format::format_8_vec4_bgra_srgb:
        case Format::format_8_vec4_bgra_unorm:
        case Format::format_8_vec4_unorm:
        case Format::format_8_vec4_snorm:
        case Format::format_8_vec4_uscaled:
        case Format::format_8_vec4_sscaled:
        case Format::format_8_vec4_uint:
        case Format::format_8_vec4_sint:
            return 8;

        case Format::format_16_scalar_unorm:
        case Format::format_16_scalar_snorm:
        case Format::format_16_scalar_uscaled:
        case Format::format_16_scalar_sscaled:
        case Format::format_16_scalar_uint:
        case Format::format_16_scalar_sint:
        case Format::format_16_scalar_float:
        case Format::format_16_vec2_unorm:
        case Format::format_16_vec2_snorm:
        case Format::format_16_vec2_uscaled:
        case Format::format_16_vec2_sscaled:
        case Format::format_16_vec2_uint:
        case Format::format_16_vec2_sint:
        case Format::format_16_vec2_float:
        case Format::format_16_vec3_unorm:
        case Format::format_16_vec3_snorm:
        case Format::format_16_vec3_uscaled:
        case Format::format_16_vec3_sscaled:
        case Format::format_16_vec3_uint:
        case Format::format_16_vec3_sint:
        case Format::format_16_vec3_float:
        case Format::format_16_vec4_unorm:
        case Format::format_16_vec4_snorm:
        case Format::format_16_vec4_uscaled:
        case Format::format_16_vec4_sscaled:
        case Format::format_16_vec4_uint:
        case Format::format_16_vec4_sint:
        case Format::format_16_vec4_float:
            return 16;

        case Format::format_32_scalar_uint:
        case Format::format_32_scalar_sint:
        case Format::format_32_scalar_float:
        case Format::format_32_vec2_uint:
        case Format::format_32_vec2_sint:
        case Format::format_32_vec2_float:
        case Format::format_32_vec3_uint:
        case Format::format_32_vec3_sint:
        case Format::format_32_vec3_float:
        case Format::format_32_vec4_uint:
        case Format::format_32_vec4_sint:
        case Format::format_32_vec4_float:
            return 32;

        case Format::format_packed1010102_vec4_unorm:
        case Format::format_packed1010102_vec4_snorm:
        case Format::format_packed1010102_vec4_bgra_unorm:
        case Format::format_packed1010102_vec4_uint:
        case Format::format_packed1010102_vec4_sint:
        case Format::format_packed111110_vec3_unorm:
            ERHE_FATAL("not common RGBA format");
            return 0;

        default:
            return 0;
   }
}
auto get_rgb_size_bytes(const Format format) -> std::size_t
{
    switch (format) {
        case Format::format_packed1010102_vec4_unorm:
        case Format::format_packed1010102_vec4_snorm:
        case Format::format_packed1010102_vec4_bgra_unorm:
        case Format::format_packed1010102_vec4_uint:
        case Format::format_packed1010102_vec4_sint:
            return 10;

        case Format::format_packed111110_vec3_unorm:
            ERHE_FATAL("not common RGB format");

        default:
            return get_rgba_size_bytes(format);
    }
}

auto get_red_size_bits(const Format format) -> std::size_t
{
    switch (format) {
        case Format::format_packed111110_vec3_unorm: return 11;
        default: return get_rgb_size_bytes(format) * 8;
    }
}
auto get_green_size_bits(const Format format) -> std::size_t
{
    switch (format) {
        case Format::format_packed111110_vec3_unorm: return 11;
        default: return get_rgb_size_bytes(format) * 8;

    }
}
auto get_blue_size_bits(const Format format) -> std::size_t
{
    switch (format) {
        case Format::format_packed111110_vec3_unorm: return 10;
        default: return get_rgb_size_bytes(format) * 8;
    }
}
auto get_alpha_size_bits(const Format format) -> std::size_t
{
    switch (format) {
        case Format::format_packed1010102_vec4_unorm:
        case Format::format_packed1010102_vec4_snorm:
        case Format::format_packed1010102_vec4_bgra_unorm:
        case Format::format_packed1010102_vec4_uint:
        case Format::format_packed1010102_vec4_sint:
            return 2;

        case Format::format_packed111110_vec3_unorm:
            return 0;

        default:
            return get_rgba_size_bytes(format) * 8;
    }
}

auto get_depth_size_bits(const Format format) -> std::size_t
{
    switch (format) {
        case Format::format_d16_unorm:           return 16;
        case Format::format_x8_d24_unorm_pack32: return 24;
        case Format::format_d32_sfloat:          return 32;
        case Format::format_s8_uint:             return 0;
        case Format::format_d24_unorm_s8_uint:   return 24;
        case Format::format_d32_sfloat_s8_uint:  return 32;
        default:                                 return 0;
    }
}

auto get_stencil_size_bits(const Format format) -> std::size_t
{
    switch (format) {
        case Format::format_d16_unorm:           return 0;
        case Format::format_x8_d24_unorm_pack32: return 0;
        case Format::format_d32_sfloat:          return 0;
        case Format::format_s8_uint:             return 8;
        case Format::format_d24_unorm_s8_uint:   return 8;
        case Format::format_d32_sfloat_s8_uint:  return 8;
        default:                                 return 0;
    }
}

auto get_unsigned_integer_format(const Format format) -> Format
{
    const std::size_t component_count = get_component_count(format);
    switch (component_count) {
        case 1:  return Format::format_32_scalar_uint;
        case 2:  return Format::format_32_vec2_uint;
        case 3:  return Format::format_32_vec3_uint;
        case 4:  return Format::format_32_vec4_uint;
        default: return Format::format_undefined;
    }
}

namespace {

// Reads component_count values of type Source (at any alignment) into the first elements of values.
template <typename Source, typename Value, typename To_value>
void read_components(const void* src, const std::size_t component_count, Value (&values)[4], const To_value to_value)
{
    const std::uint8_t* const bytes = static_cast<const std::uint8_t*>(src);
    for (std::size_t i = 0; i < component_count; ++i) {
        Source component{};
        memcpy(&component, bytes + (i * sizeof(Source)), sizeof(Source));
        values[i] = to_value(component);
    }
}

template <typename Source, typename Value>
void read_components(const void* src, const std::size_t component_count, Value (&values)[4])
{
    read_components<Source>(src, component_count, values, [](const Source component) { return static_cast<Value>(component); });
}

[[nodiscard]] auto srgb8_to_linear(const std::uint8_t v) -> float
{
    return srgb_to_linear(unorm8_to_float(v));
}

[[nodiscard]] auto read_packed(const void* src) -> std::uint32_t
{
    std::uint32_t packed{0};
    memcpy(&packed, src, sizeof(packed));
    return packed;
}

// Two's complement value of the low bit_count bits.
[[nodiscard]] auto sign_extend(const std::uint32_t bits, const std::uint32_t bit_count) -> std::int32_t
{
    const std::uint32_t sign_bit = 1u << (bit_count - 1u);
    const std::uint32_t value    = bits & ((1u << bit_count) - 1u);
    return static_cast<std::int32_t>(value ^ sign_bit) - static_cast<std::int32_t>(sign_bit);
}

// NaN is 0, a value outside the range is its nearest end; the plain cast is undefined for both.
template <typename Integer>
[[nodiscard]] auto float_to_integer(const float v) -> Integer
{
    if (std::isnan(v)) {
        return Integer{0};
    }
    const double lowest  = static_cast<double>(std::numeric_limits<Integer>::lowest());
    const double highest = static_cast<double>(std::numeric_limits<Integer>::max());
    return static_cast<Integer>(std::clamp(static_cast<double>(v), lowest, highest));
}

class Value_range
{
public:
    float lowest {0.0f};
    float highest{0.0f};
};

// The values an 8 or 16 bit integer format holds; empty for every other format.
[[nodiscard]] auto get_value_range(const Format format) -> std::optional<Value_range>
{
    switch (format) {
        case Format::format_8_scalar_unorm:
        case Format::format_8_vec2_unorm:
        case Format::format_8_vec3_unorm:
        case Format::format_8_vec4_unorm:
        case Format::format_16_scalar_unorm:
        case Format::format_16_vec2_unorm:
        case Format::format_16_vec3_unorm:
        case Format::format_16_vec4_unorm: return Value_range{0.0f, 1.0f};
        case Format::format_8_scalar_snorm:
        case Format::format_8_vec2_snorm:
        case Format::format_8_vec3_snorm:
        case Format::format_8_vec4_snorm:
        case Format::format_16_scalar_snorm:
        case Format::format_16_vec2_snorm:
        case Format::format_16_vec3_snorm:
        case Format::format_16_vec4_snorm: return Value_range{-1.0f, 1.0f};
        case Format::format_8_scalar_uint:
        case Format::format_8_vec2_uint:
        case Format::format_8_vec3_uint:
        case Format::format_8_vec4_uint:   return Value_range{0.0f, 255.0f};
        case Format::format_8_scalar_sint:
        case Format::format_8_vec2_sint:
        case Format::format_8_vec3_sint:
        case Format::format_8_vec4_sint:   return Value_range{-128.0f, 127.0f};
        case Format::format_16_scalar_uint:
        case Format::format_16_vec2_uint:
        case Format::format_16_vec3_uint:
        case Format::format_16_vec4_uint:  return Value_range{0.0f, 65535.0f};
        case Format::format_16_scalar_sint:
        case Format::format_16_vec2_sint:
        case Format::format_16_vec3_sint:
        case Format::format_16_vec4_sint:  return Value_range{-32768.0f, 32767.0f};
        default:                           return {};
    }
}

} // anonymous namespace

void convert(const void* src, const Format src_format, void* dst, const Format dst_format, const float scale)
{
    if (src == nullptr) {
        const std::size_t size = get_format_size_bytes(dst_format);
        memset(dst, 0, size);
        return;
    }
    if ((dst_format == src_format) && (scale == 1.0f)) {
        const std::size_t size = get_format_size_bytes(dst_format);
        memcpy(dst, src, size);
        return;
    }

    uint32_t          ui_value[4] = { 0, 0, 0, 0 };
    int32_t           i_value [4] = { 0, 0, 0, 0 };
    float             f_value [4] = { 0.0f, 0.0f, 0.0f, 0.0f };
    const Format_kind src_kind    = get_format_kind(src_format);
    const Format_kind dst_kind    = get_format_kind(dst_format);
    switch (src_format) {
        case Format::format_8_scalar_sint:       read_components<std::int8_t>(src, 1, i_value); break;
        case Format::format_8_vec2_sint:         read_components<std::int8_t>(src, 2, i_value); break;
        case Format::format_8_vec3_sint:         read_components<std::int8_t>(src, 3, i_value); break;
        case Format::format_8_vec4_sint:         read_components<std::int8_t>(src, 4, i_value); break;

        case Format::format_8_scalar_uint:       read_components<std::uint8_t>(src, 1, ui_value); break;
        case Format::format_8_vec2_uint:         read_components<std::uint8_t>(src, 2, ui_value); break;
        case Format::format_8_vec3_uint:         read_components<std::uint8_t>(src, 3, ui_value); break;
        case Format::format_8_vec4_uint:         read_components<std::uint8_t>(src, 4, ui_value); break;

        case Format::format_8_scalar_snorm:      read_components<std::int8_t>(src, 1, f_value, snorm8_to_float); break;
        case Format::format_8_vec2_snorm:        read_components<std::int8_t>(src, 2, f_value, snorm8_to_float); break;
        case Format::format_8_vec3_snorm:        read_components<std::int8_t>(src, 3, f_value, snorm8_to_float); break;
        case Format::format_8_vec4_snorm:        read_components<std::int8_t>(src, 4, f_value, snorm8_to_float); break;

        case Format::format_8_scalar_unorm:      read_components<std::uint8_t>(src, 1, f_value, unorm8_to_float); break;
        case Format::format_8_vec2_unorm:        read_components<std::uint8_t>(src, 2, f_value, unorm8_to_float); break;
        case Format::format_8_vec3_unorm:        read_components<std::uint8_t>(src, 3, f_value, unorm8_to_float); break;
        case Format::format_8_vec4_unorm:        read_components<std::uint8_t>(src, 4, f_value, unorm8_to_float); break;

        case Format::format_8_scalar_sscaled:    read_components<std::int8_t>(src, 1, f_value); break;
        case Format::format_8_vec2_sscaled:      read_components<std::int8_t>(src, 2, f_value); break;
        case Format::format_8_vec3_sscaled:      read_components<std::int8_t>(src, 3, f_value); break;
        case Format::format_8_vec4_sscaled:      read_components<std::int8_t>(src, 4, f_value); break;

        case Format::format_8_scalar_uscaled:    read_components<std::uint8_t>(src, 1, f_value); break;
        case Format::format_8_vec2_uscaled:      read_components<std::uint8_t>(src, 2, f_value); break;
        case Format::format_8_vec3_uscaled:      read_components<std::uint8_t>(src, 3, f_value); break;
        case Format::format_8_vec4_uscaled:      read_components<std::uint8_t>(src, 4, f_value); break;

        case Format::format_8_scalar_srgb:       read_components<std::uint8_t>(src, 1, f_value, srgb8_to_linear); break;
        case Format::format_8_vec2_srgb:         read_components<std::uint8_t>(src, 2, f_value, srgb8_to_linear); break;
        case Format::format_8_vec3_srgb:         read_components<std::uint8_t>(src, 3, f_value, srgb8_to_linear); break;
        case Format::format_8_vec4_srgb:
        case Format::format_8_vec4_bgra_srgb: {
            std::uint8_t rgba[4];
            memcpy(&rgba[0], src, sizeof(rgba));
            if (src_format == Format::format_8_vec4_bgra_srgb) {
                std::swap(rgba[0], rgba[2]);
            }
            f_value[0] = srgb8_to_linear(rgba[0]);
            f_value[1] = srgb8_to_linear(rgba[1]);
            f_value[2] = srgb8_to_linear(rgba[2]);
            f_value[3] = unorm8_to_float(rgba[3]);
            break;
        }
        case Format::format_8_vec4_bgra_unorm: {
            read_components<std::uint8_t>(src, 4, f_value, unorm8_to_float);
            std::swap(f_value[0], f_value[2]);
            break;
        }

        case Format::format_16_scalar_sint:      read_components<std::int16_t>(src, 1, i_value); break;
        case Format::format_16_vec2_sint:        read_components<std::int16_t>(src, 2, i_value); break;
        case Format::format_16_vec3_sint:        read_components<std::int16_t>(src, 3, i_value); break;
        case Format::format_16_vec4_sint:        read_components<std::int16_t>(src, 4, i_value); break;

        case Format::format_16_scalar_uint:      read_components<std::uint16_t>(src, 1, ui_value); break;
        case Format::format_16_vec2_uint:        read_components<std::uint16_t>(src, 2, ui_value); break;
        case Format::format_16_vec3_uint:        read_components<std::uint16_t>(src, 3, ui_value); break;
        case Format::format_16_vec4_uint:        read_components<std::uint16_t>(src, 4, ui_value); break;

        case Format::format_16_scalar_snorm:     read_components<std::int16_t>(src, 1, f_value, snorm16_to_float); break;
        case Format::format_16_vec2_snorm:       read_components<std::int16_t>(src, 2, f_value, snorm16_to_float); break;
        case Format::format_16_vec3_snorm:       read_components<std::int16_t>(src, 3, f_value, snorm16_to_float); break;
        case Format::format_16_vec4_snorm:       read_components<std::int16_t>(src, 4, f_value, snorm16_to_float); break;

        case Format::format_16_scalar_unorm:     read_components<std::uint16_t>(src, 1, f_value, unorm16_to_float); break;
        case Format::format_16_vec2_unorm:       read_components<std::uint16_t>(src, 2, f_value, unorm16_to_float); break;
        case Format::format_16_vec3_unorm:       read_components<std::uint16_t>(src, 3, f_value, unorm16_to_float); break;
        case Format::format_16_vec4_unorm:       read_components<std::uint16_t>(src, 4, f_value, unorm16_to_float); break;

        case Format::format_16_scalar_sscaled:   read_components<std::int16_t>(src, 1, f_value); break;
        case Format::format_16_vec2_sscaled:     read_components<std::int16_t>(src, 2, f_value); break;
        case Format::format_16_vec3_sscaled:     read_components<std::int16_t>(src, 3, f_value); break;
        case Format::format_16_vec4_sscaled:     read_components<std::int16_t>(src, 4, f_value); break;

        case Format::format_16_scalar_uscaled:   read_components<std::uint16_t>(src, 1, f_value); break;
        case Format::format_16_vec2_uscaled:     read_components<std::uint16_t>(src, 2, f_value); break;
        case Format::format_16_vec3_uscaled:     read_components<std::uint16_t>(src, 3, f_value); break;
        case Format::format_16_vec4_uscaled:     read_components<std::uint16_t>(src, 4, f_value); break;

        case Format::format_16_scalar_float:     read_components<std::uint16_t>(src, 1, f_value, glm::unpackHalf1x16); break;
        case Format::format_16_vec2_float:       read_components<std::uint16_t>(src, 2, f_value, glm::unpackHalf1x16); break;
        case Format::format_16_vec3_float:       read_components<std::uint16_t>(src, 3, f_value, glm::unpackHalf1x16); break;
        case Format::format_16_vec4_float:       read_components<std::uint16_t>(src, 4, f_value, glm::unpackHalf1x16); break;

        case Format::format_32_scalar_float:     read_components<float>(src, 1, f_value); break;
        case Format::format_32_vec2_float:       read_components<float>(src, 2, f_value); break;
        case Format::format_32_vec3_float:       read_components<float>(src, 3, f_value); break;
        case Format::format_32_vec4_float:       read_components<float>(src, 4, f_value); break;

        case Format::format_32_scalar_sint:      read_components<std::int32_t>(src, 1, i_value); break;
        case Format::format_32_vec2_sint:        read_components<std::int32_t>(src, 2, i_value); break;
        case Format::format_32_vec3_sint:        read_components<std::int32_t>(src, 3, i_value); break;
        case Format::format_32_vec4_sint:        read_components<std::int32_t>(src, 4, i_value); break;

        case Format::format_32_scalar_uint:      read_components<std::uint32_t>(src, 1, ui_value); break;
        case Format::format_32_vec2_uint:        read_components<std::uint32_t>(src, 2, ui_value); break;
        case Format::format_32_vec3_uint:        read_components<std::uint32_t>(src, 3, ui_value); break;
        case Format::format_32_vec4_uint:        read_components<std::uint32_t>(src, 4, ui_value); break;

        case Format::format_packed1010102_vec4_unorm:
        case Format::format_packed1010102_vec4_bgra_unorm: {
            const glm::vec4 value = glm::unpackUnorm3x10_1x2(read_packed(src));
            f_value[0] = value.x;
            f_value[1] = value.y;
            f_value[2] = value.z;
            f_value[3] = value.w;
            if (src_format == Format::format_packed1010102_vec4_bgra_unorm) {
                std::swap(f_value[0], f_value[2]);
            }
            break;
        }
        case Format::format_packed1010102_vec4_snorm: {
            const glm::vec4 value = glm::unpackSnorm3x10_1x2(read_packed(src));
            f_value[0] = value.x;
            f_value[1] = value.y;
            f_value[2] = value.z;
            f_value[3] = value.w;
            break;
        }
        case Format::format_packed1010102_vec4_uint: {
            const std::uint32_t packed = read_packed(src);
            ui_value[0] = (packed      ) & 0x3ffu;
            ui_value[1] = (packed >> 10) & 0x3ffu;
            ui_value[2] = (packed >> 20) & 0x3ffu;
            ui_value[3] = (packed >> 30);
            break;
        }
        case Format::format_packed1010102_vec4_sint: {
            const std::uint32_t packed = read_packed(src);
            i_value[0] = sign_extend(packed,       10);
            i_value[1] = sign_extend(packed >> 10, 10);
            i_value[2] = sign_extend(packed >> 20, 10);
            i_value[3] = sign_extend(packed >> 30,  2);
            break;
        }
        case Format::format_packed111110_vec3_unorm: {
            // Unsigned small floats, as the write below stores them.
            const glm::vec3 value = glm::unpackF2x11_1x10(read_packed(src));
            f_value[0] = value.x;
            f_value[1] = value.y;
            f_value[2] = value.z;
            break;
        }

        // Undefined, block-compressed and depth / stencil formats have no components to read.
        default: {
            ERHE_FATAL("convert(): %s is not a source format", c_str(src_format));
        }
    }

    switch (dst_kind) {
        case Format_kind::format_kind_float: {
            switch (src_kind) {
                case Format_kind::format_kind_float: {
                    break;
                }
                case Format_kind::format_kind_signed_integer: {
                    f_value[0] = static_cast<float>(i_value[0]);
                    f_value[1] = static_cast<float>(i_value[1]);
                    f_value[2] = static_cast<float>(i_value[2]);
                    f_value[3] = static_cast<float>(i_value[3]);
                    break;
                }
                case Format_kind::format_kind_unsigned_integer: {
                    f_value[0] = static_cast<float>(ui_value[0]);
                    f_value[1] = static_cast<float>(ui_value[1]);
                    f_value[2] = static_cast<float>(ui_value[2]);
                    f_value[3] = static_cast<float>(ui_value[3]);
                    break;
                }
                default: {
                    ERHE_FATAL("Unsupported path in convert()");
                    break;
                }
            }
            break;
        }

        case Format_kind::format_kind_signed_integer: {
            switch (src_kind) {
                case Format_kind::format_kind_float: {
                    i_value[0] = float_to_integer<int32_t>(f_value[0]);
                    i_value[1] = float_to_integer<int32_t>(f_value[1]);
                    i_value[2] = float_to_integer<int32_t>(f_value[2]);
                    i_value[3] = float_to_integer<int32_t>(f_value[3]);
                    break;
                }
                case Format_kind::format_kind_signed_integer: {
                    break;
                }
                case Format_kind::format_kind_unsigned_integer: {
                    i_value[0] = static_cast<uint32_t>(std::min(ui_value[0], static_cast<uint32_t>(std::numeric_limits<int32_t>::max())));
                    i_value[1] = static_cast<uint32_t>(std::min(ui_value[1], static_cast<uint32_t>(std::numeric_limits<int32_t>::max())));
                    i_value[2] = static_cast<uint32_t>(std::min(ui_value[2], static_cast<uint32_t>(std::numeric_limits<int32_t>::max())));
                    i_value[3] = static_cast<uint32_t>(std::min(ui_value[3], static_cast<uint32_t>(std::numeric_limits<int32_t>::max())));
                    break;
                }
                default: {
                    ERHE_FATAL("Unsupported path in convert()");
                    break;
                }
            }
            break;
        }

        case Format_kind::format_kind_unsigned_integer: {
            switch (src_kind) {
                case Format_kind::format_kind_float: {
                    ui_value[0] = float_to_integer<uint32_t>(f_value[0]);
                    ui_value[1] = float_to_integer<uint32_t>(f_value[1]);
                    ui_value[2] = float_to_integer<uint32_t>(f_value[2]);
                    ui_value[3] = float_to_integer<uint32_t>(f_value[3]);
                    break;
                }
                case Format_kind::format_kind_signed_integer: {
                    ui_value[0] = static_cast<uint32_t>(std::max(0, i_value[0]));
                    ui_value[1] = static_cast<uint32_t>(std::max(0, i_value[1]));
                    ui_value[2] = static_cast<uint32_t>(std::max(0, i_value[2]));
                    ui_value[3] = static_cast<uint32_t>(std::max(0, i_value[3]));
                    break;
                }
                case Format_kind::format_kind_unsigned_integer: {
                    break;
                }
                default: {
                    ERHE_FATAL("Unsupported path in convert()");
                    break;
                }
            }
            break;
        }

        default: {
            ERHE_FATAL("Unsupported path in convert()");
        }
    }

    switch (dst_format) {
        case Format::format_8_scalar_sint: {
            ERHE_VERIFY(i_value[0] >= std::numeric_limits<int8_t>::lowest());
            ERHE_VERIFY(i_value[0] <= std::numeric_limits<int8_t>::max());
            int8_t i[1];
            i[0] = static_cast<int8_t>(i_value[0]);
            memcpy(dst, &i[0], 1 * sizeof(int8_t));
            break;
        }
        case Format::format_8_vec2_sint: {
            ERHE_VERIFY(i_value[0] >= std::numeric_limits<int8_t>::lowest());
            ERHE_VERIFY(i_value[1] >= std::numeric_limits<int8_t>::lowest());
            ERHE_VERIFY(i_value[0] <= std::numeric_limits<int8_t>::max());
            ERHE_VERIFY(i_value[1] <= std::numeric_limits<int8_t>::max());
            int8_t i[2];
            i[0] = static_cast<int8_t>(i_value[0]);
            i[1] = static_cast<int8_t>(i_value[1]);
            memcpy(dst, &i[0], 2 * sizeof(int8_t));
            break;
        }
        case Format::format_8_vec3_sint: {
            ERHE_VERIFY(i_value[0] >= std::numeric_limits<int8_t>::lowest());
            ERHE_VERIFY(i_value[1] >= std::numeric_limits<int8_t>::lowest());
            ERHE_VERIFY(i_value[2] >= std::numeric_limits<int8_t>::lowest());
            ERHE_VERIFY(i_value[0] <= std::numeric_limits<int8_t>::max());
            ERHE_VERIFY(i_value[1] <= std::numeric_limits<int8_t>::max());
            ERHE_VERIFY(i_value[2] <= std::numeric_limits<int8_t>::max());
            int8_t i[3];
            i[0] = static_cast<int8_t>(i_value[0]);
            i[1] = static_cast<int8_t>(i_value[1]);
            i[2] = static_cast<int8_t>(i_value[2]);
            memcpy(dst, &i[0], 3 * sizeof(int8_t));
            break;
        }
        case Format::format_8_vec4_sint: {
            ERHE_VERIFY(i_value[0] >= std::numeric_limits<int8_t>::lowest());
            ERHE_VERIFY(i_value[1] >= std::numeric_limits<int8_t>::lowest());
            ERHE_VERIFY(i_value[2] >= std::numeric_limits<int8_t>::lowest());
            ERHE_VERIFY(i_value[3] >= std::numeric_limits<int8_t>::lowest());
            ERHE_VERIFY(i_value[0] <= std::numeric_limits<int8_t>::max());
            ERHE_VERIFY(i_value[1] <= std::numeric_limits<int8_t>::max());
            ERHE_VERIFY(i_value[2] <= std::numeric_limits<int8_t>::max());
            ERHE_VERIFY(i_value[3] <= std::numeric_limits<int8_t>::max());
            int8_t i[4];
            i[0] = static_cast<int8_t>(i_value[0]);
            i[1] = static_cast<int8_t>(i_value[1]);
            i[2] = static_cast<int8_t>(i_value[2]);
            i[3] = static_cast<int8_t>(i_value[3]);
            memcpy(dst, &i[0], 4 * sizeof(int8_t));
            break;
        }

        case Format::format_8_scalar_uint: {
            ERHE_VERIFY(ui_value[0] <= std::numeric_limits<uint8_t>::max());
            uint8_t ui[1];
            ui[0] = static_cast<uint8_t>(ui_value[0]);
            memcpy(dst, &ui[0], 1 * sizeof(uint8_t));
            break;
        }
        case Format::format_8_vec2_uint: {
            ERHE_VERIFY(ui_value[0] <= std::numeric_limits<uint8_t>::max());
            ERHE_VERIFY(ui_value[1] <= std::numeric_limits<uint8_t>::max());
            uint8_t ui[2];
            ui[0] = static_cast<uint8_t>(ui_value[0]);
            ui[1] = static_cast<uint8_t>(ui_value[1]);
            memcpy(dst, &ui[0], 2 * sizeof(uint8_t));
            break;
        }
        case Format::format_8_vec3_uint:
        {
            ERHE_VERIFY(ui_value[0] <= std::numeric_limits<uint8_t>::max());
            ERHE_VERIFY(ui_value[1] <= std::numeric_limits<uint8_t>::max());
            ERHE_VERIFY(ui_value[2] <= std::numeric_limits<uint8_t>::max());
            uint8_t ui[3];
            ui[0] = static_cast<uint8_t>(ui_value[0]);
            ui[1] = static_cast<uint8_t>(ui_value[1]);
            ui[2] = static_cast<uint8_t>(ui_value[2]);
            memcpy(dst, &ui[0], 3 * sizeof(uint8_t));
            break;
        }
        case Format::format_8_vec4_uint:
        {
            ERHE_VERIFY(ui_value[0] <= std::numeric_limits<uint8_t>::max());
            ERHE_VERIFY(ui_value[1] <= std::numeric_limits<uint8_t>::max());
            ERHE_VERIFY(ui_value[2] <= std::numeric_limits<uint8_t>::max());
            ERHE_VERIFY(ui_value[3] <= std::numeric_limits<uint8_t>::max());
            uint8_t ui[4];
            ui[0] = static_cast<uint8_t>(ui_value[0]);
            ui[1] = static_cast<uint8_t>(ui_value[1]);
            ui[2] = static_cast<uint8_t>(ui_value[2]);
            ui[3] = static_cast<uint8_t>(ui_value[3]);
            memcpy(dst, &ui[0], 4 * sizeof(uint8_t));
            break;
        }

        case Format::format_8_scalar_snorm: {
            float fx = f_value[0] / scale;
            ERHE_VERIFY(fx >= -1.001f);
            ERHE_VERIFY(fx <= 1.001f);
            int8_t i[2];
            i[0] = float_to_snorm8(fx);
            memcpy(dst, &i[0], 1 * sizeof(int8_t));
            break;
        }
        case Format::format_8_vec2_snorm: {
            const float fx = f_value[0] / scale;
            const float fy = f_value[1] / scale;
            ERHE_VERIFY(fx >= -1.001f);
            ERHE_VERIFY(fy >= -1.001f);
            ERHE_VERIFY(fx <= 1.001f);
            ERHE_VERIFY(fy <= 1.001f);
            int8_t i[2];
            i[0] = float_to_snorm8(fx);
            i[1] = float_to_snorm8(fy);
            memcpy(dst, &i[0], 2 * sizeof(int8_t));
            break;
        }
        case Format::format_8_vec3_snorm: {
            const float fx = f_value[0] / scale;
            const float fy = f_value[1] / scale;
            const float fz = f_value[2] / scale;
            ERHE_VERIFY(fx >= -1.001f);
            ERHE_VERIFY(fy >= -1.001f);
            ERHE_VERIFY(fz >= -1.001f);
            ERHE_VERIFY(fx <=  1.001f);
            ERHE_VERIFY(fy <=  1.001f);
            ERHE_VERIFY(fz <=  1.001f);
            uint8_t i[3];
            i[0] = float_to_snorm8(fx);
            i[1] = float_to_snorm8(fy);
            i[2] = float_to_snorm8(fz);
            memcpy(dst, &i[0], 3 * sizeof(int8_t));
            break;
        }
        case Format::format_8_vec4_snorm: {
            const float fx = f_value[0] / scale;
            const float fy = f_value[1] / scale;
            const float fz = f_value[2] / scale;
            const float fw = f_value[3] / scale;
            ERHE_VERIFY(fx >= -1.001f);
            ERHE_VERIFY(fy >= -1.001f);
            ERHE_VERIFY(fz >= -1.001f);
            ERHE_VERIFY(fw >= -1.001f);
            ERHE_VERIFY(fx <=  1.001f);
            ERHE_VERIFY(fy <=  1.001f);
            ERHE_VERIFY(fz <=  1.001f);
            ERHE_VERIFY(fw <=  1.001f);
            int8_t i[4];
            i[0] = float_to_snorm8(fx);
            i[1] = float_to_snorm8(fy);
            i[2] = float_to_snorm8(fz);
            i[3] = float_to_snorm8(fw);
            memcpy(dst, &i[0], 4 * sizeof(int8_t));
            break;
        }

        case Format::format_8_scalar_srgb: {
            const float fx     = f_value[0] / scale;
            const float srgb_x = linear_rgb_to_srgb(fx);
            uint8_t ui[1];
            ui[0] = float_to_unorm8(srgb_x);
            memcpy(dst, &ui[0], 1 * sizeof(uint8_t));
            break;
        }
        case Format::format_8_vec2_srgb: {
            const float fx     = f_value[0] / scale;
            const float fy     = f_value[1] / scale;
            const float srgb_x = linear_rgb_to_srgb(fx);
            const float srgb_y = linear_rgb_to_srgb(fy);
            uint8_t ui[2];
            ui[0] = float_to_unorm8(srgb_x);
            ui[1] = float_to_unorm8(srgb_y);
            memcpy(dst, &ui[0], 2 * sizeof(uint8_t));
            break;
        }
        case Format::format_8_vec3_srgb: {
            const float fx     = f_value[0] / scale;
            const float fy     = f_value[1] / scale;
            const float fz     = f_value[2] / scale;
            const float srgb_x = linear_rgb_to_srgb(fx);
            const float srgb_y = linear_rgb_to_srgb(fy);
            const float srgb_z = linear_rgb_to_srgb(fz);
            uint8_t ui[3];
            ui[0] = float_to_unorm8(srgb_x);
            ui[1] = float_to_unorm8(srgb_y);
            ui[2] = float_to_unorm8(srgb_z);
            memcpy(dst, &ui[0], 3 * sizeof(uint8_t));
            break;
        }
        case Format::format_8_vec4_srgb: {
            const float fx     = f_value[0] / scale;
            const float fy     = f_value[1] / scale;
            const float fz     = f_value[2] / scale;
            const float fw     = f_value[3] / scale;
            const float srgb_x = linear_rgb_to_srgb(fx);
            const float srgb_y = linear_rgb_to_srgb(fy);
            const float srgb_z = linear_rgb_to_srgb(fz);
            uint8_t ui[4];
            ui[0] = float_to_unorm8(srgb_x);
            ui[1] = float_to_unorm8(srgb_y);
            ui[2] = float_to_unorm8(srgb_z);
            ui[3] = float_to_unorm8(fw);
            memcpy(dst, &ui[0], 4 * sizeof(uint8_t));
            break;
        }
        case Format::format_8_vec4_bgra_srgb: {
            const float fx     = f_value[0] / scale;
            const float fy     = f_value[1] / scale;
            const float fz     = f_value[2] / scale;
            const float fw     = f_value[3] / scale;
            const float srgb_x = linear_rgb_to_srgb(fx);
            const float srgb_y = linear_rgb_to_srgb(fy);
            const float srgb_z = linear_rgb_to_srgb(fz);
            uint8_t ui[4];
            ui[0] = float_to_unorm8(srgb_z); // B
            ui[1] = float_to_unorm8(srgb_y); // G
            ui[2] = float_to_unorm8(srgb_x); // R
            ui[3] = float_to_unorm8(fw);     // A
            memcpy(dst, &ui[0], 4 * sizeof(uint8_t));
            break;
        }
        case Format::format_8_vec4_bgra_unorm: {
            const float fx = f_value[0] / scale;
            const float fy = f_value[1] / scale;
            const float fz = f_value[2] / scale;
            const float fw = f_value[3] / scale;
            uint8_t ui[4];
            ui[0] = float_to_unorm8(fz); // B
            ui[1] = float_to_unorm8(fy); // G
            ui[2] = float_to_unorm8(fx); // R
            ui[3] = float_to_unorm8(fw); // A
            memcpy(dst, &ui[0], 4 * sizeof(uint8_t));
            break;
        }

        case Format::format_8_scalar_unorm: {
            const float fx = f_value[0] / scale;
            ERHE_VERIFY(fx <= 1.001f);
            uint8_t ui[1];
            ui[0] = float_to_unorm8(fx);
            memcpy(dst, &ui[0], 1 * sizeof(uint8_t));
            break;
        }
        case Format::format_8_vec2_unorm: {
            const float fx = f_value[0] / scale;
            const float fy = f_value[1] / scale;
            ERHE_VERIFY(fx <= 1.001f);
            ERHE_VERIFY(fy <= 1.001f);
            uint8_t ui[2];
            ui[0] = float_to_unorm8(fx);
            ui[1] = float_to_unorm8(fy);
            memcpy(dst, &ui[0], 2 * sizeof(uint8_t));
            break;
        }
        case Format::format_8_vec3_unorm: {
            const float fx = f_value[0] / scale;
            const float fy = f_value[1] / scale;
            const float fz = f_value[2] / scale;
            ERHE_VERIFY(fx <= 1.001f);
            ERHE_VERIFY(fy <= 1.001f);
            ERHE_VERIFY(fz <= 1.001f);
            uint8_t ui[3];
            ui[0] = float_to_unorm8(fx);
            ui[1] = float_to_unorm8(fy);
            ui[2] = float_to_unorm8(fz);
            memcpy(dst, &ui[0], 3 * sizeof(uint8_t));
            break;
        }
        case Format::format_8_vec4_unorm: {
            const float fx = f_value[0] / scale;
            const float fy = f_value[1] / scale;
            const float fz = f_value[2] / scale;
            const float fw = f_value[3] / scale;
            ERHE_VERIFY(fx <= 1.001f);
            ERHE_VERIFY(fy <= 1.001f);
            ERHE_VERIFY(fz <= 1.001f);
            ERHE_VERIFY(fw <= 1.001f);
            uint8_t ui[4];
            ui[0] = float_to_unorm8(fx);
            ui[1] = float_to_unorm8(fy);
            ui[2] = float_to_unorm8(fz);
            ui[3] = float_to_unorm8(fw);
            memcpy(dst, &ui[0], 4 * sizeof(uint8_t));
            break;
        }

        case Format::format_16_scalar_sint: {
            ERHE_VERIFY(i_value[0] >= std::numeric_limits<int16_t>::lowest());
            ERHE_VERIFY(i_value[0] <= std::numeric_limits<int16_t>::max());
            int16_t i[1];
            i[0] = static_cast<int16_t>(i_value[0]);
            memcpy(dst, &i[0], 1 * sizeof(int16_t));
            break;
        }
        case Format::format_16_vec2_sint: {
            ERHE_VERIFY(i_value[0] >= std::numeric_limits<int16_t>::lowest());
            ERHE_VERIFY(i_value[1] >= std::numeric_limits<int16_t>::lowest());
            ERHE_VERIFY(i_value[0] <= std::numeric_limits<int16_t>::max());
            ERHE_VERIFY(i_value[1] <= std::numeric_limits<int16_t>::max());
            int16_t i[2];
            i[0] = static_cast<int16_t>(i_value[0]);
            i[1] = static_cast<int16_t>(i_value[1]);
            memcpy(dst, &i[0], 2 * sizeof(int16_t));
            break;
        }
        case Format::format_16_vec3_sint: {
            ERHE_VERIFY(i_value[0] >= std::numeric_limits<int16_t>::lowest());
            ERHE_VERIFY(i_value[1] >= std::numeric_limits<int16_t>::lowest());
            ERHE_VERIFY(i_value[2] >= std::numeric_limits<int16_t>::lowest());
            ERHE_VERIFY(i_value[0] <= std::numeric_limits<int16_t>::max());
            ERHE_VERIFY(i_value[1] <= std::numeric_limits<int16_t>::max());
            ERHE_VERIFY(i_value[2] <= std::numeric_limits<int16_t>::max());
            int16_t i[3];
            i[0] = static_cast<int16_t>(i_value[0]);
            i[1] = static_cast<int16_t>(i_value[1]);
            i[2] = static_cast<int16_t>(i_value[2]);
            memcpy(dst, &i[0], 3 * sizeof(int16_t));
            break;
        }
        case Format::format_16_vec4_sint: {
            ERHE_VERIFY(i_value[0] >= std::numeric_limits<int16_t>::lowest());
            ERHE_VERIFY(i_value[1] >= std::numeric_limits<int16_t>::lowest());
            ERHE_VERIFY(i_value[2] >= std::numeric_limits<int16_t>::lowest());
            ERHE_VERIFY(i_value[3] >= std::numeric_limits<int16_t>::lowest());
            ERHE_VERIFY(i_value[0] <= std::numeric_limits<int16_t>::max());
            ERHE_VERIFY(i_value[1] <= std::numeric_limits<int16_t>::max());
            ERHE_VERIFY(i_value[2] <= std::numeric_limits<int16_t>::max());
            ERHE_VERIFY(i_value[3] <= std::numeric_limits<int16_t>::max());
            int16_t i[4];
            i[0] = static_cast<int16_t>(i_value[0]);
            i[1] = static_cast<int16_t>(i_value[1]);
            i[2] = static_cast<int16_t>(i_value[2]);
            i[3] = static_cast<int16_t>(i_value[3]);
            memcpy(dst, &i[0], 4 * sizeof(int16_t));
            break;
        }

        case Format::format_16_scalar_uint: {
            ERHE_VERIFY(ui_value[0] <= std::numeric_limits<uint16_t>::max());
            uint16_t ui[1];
            ui[0] = static_cast<uint16_t>(ui_value[0]);
            memcpy(dst, &ui[0], 1 * sizeof(uint16_t));
            break;
        }
        case Format::format_16_vec2_uint: {
            ERHE_VERIFY(ui_value[0] <= std::numeric_limits<uint16_t>::max());
            ERHE_VERIFY(ui_value[1] <= std::numeric_limits<uint16_t>::max());
            uint16_t ui[2];
            ui[0] = static_cast<uint16_t>(ui_value[0]);
            ui[1] = static_cast<uint16_t>(ui_value[1]);
            memcpy(dst, &ui[0], 2 * sizeof(uint16_t));
            break;
        }
        case Format::format_16_vec3_uint: {
            ERHE_VERIFY(ui_value[0] <= std::numeric_limits<uint16_t>::max());
            ERHE_VERIFY(ui_value[1] <= std::numeric_limits<uint16_t>::max());
            ERHE_VERIFY(ui_value[2] <= std::numeric_limits<uint16_t>::max());
            uint16_t ui[3];
            ui[0] = static_cast<uint16_t>(ui_value[0]);
            ui[1] = static_cast<uint16_t>(ui_value[1]);
            ui[2] = static_cast<uint16_t>(ui_value[2]);
            memcpy(dst, &ui[0], 3 * sizeof(uint16_t));
            break;
        }
        case Format::format_16_vec4_uint: {
            ERHE_VERIFY(ui_value[0] <= std::numeric_limits<uint16_t>::max());
            ERHE_VERIFY(ui_value[1] <= std::numeric_limits<uint16_t>::max());
            ERHE_VERIFY(ui_value[2] <= std::numeric_limits<uint16_t>::max());
            ERHE_VERIFY(ui_value[3] <= std::numeric_limits<uint16_t>::max());
            uint16_t ui[4];
            ui[0] = static_cast<uint16_t>(ui_value[0]);
            ui[1] = static_cast<uint16_t>(ui_value[1]);
            ui[2] = static_cast<uint16_t>(ui_value[2]);
            ui[3] = static_cast<uint16_t>(ui_value[3]);
            memcpy(dst, &ui[0], 4 * sizeof(uint16_t));
            break;
        }

        case Format::format_16_scalar_snorm: {
            float fx = f_value[0] / scale;
            ERHE_VERIFY(fx >= -1.001f);
            ERHE_VERIFY(fx <= 1.001f);
            int16_t i[1];
            i[0] = float_to_snorm16(fx);
            memcpy(dst, &i[0], 1 * sizeof(int16_t));
            break;
        }
        case Format::format_16_vec2_snorm: {
            const float fx = f_value[0] / scale;
            const float fy = f_value[1] / scale;
            ERHE_VERIFY(fx >= -1.001f);
            ERHE_VERIFY(fy >= -1.001f);
            ERHE_VERIFY(fx <= 1.001f);
            ERHE_VERIFY(fy <= 1.001f);
            int16_t i[2];
            i[0] = float_to_snorm16(fx);
            i[1] = float_to_snorm16(fy);
            memcpy(dst, &i[0], 2 * sizeof(int16_t));
            break;
        }
        case Format::format_16_vec3_snorm: {
            const float fx = f_value[0] / scale;
            const float fy = f_value[1] / scale;
            const float fz = f_value[2] / scale;
            ERHE_VERIFY(fx >= -1.001f);
            ERHE_VERIFY(fy >= -1.001f);
            ERHE_VERIFY(fz >= -1.001f);
            ERHE_VERIFY(fx <= 1.001f);
            ERHE_VERIFY(fy <= 1.001f);
            ERHE_VERIFY(fz <= 1.001f);
            int16_t i[3];
            i[0] = float_to_snorm16(fx);
            i[1] = float_to_snorm16(fy);
            i[2] = float_to_snorm16(fz);
            memcpy(dst, &i[0], 3 * sizeof(int16_t));
            break;
        }
        case Format::format_16_vec4_snorm: {
            const float fx = f_value[0] / scale;
            const float fy = f_value[1] / scale;
            const float fz = f_value[2] / scale;
            const float fw = f_value[3] / scale;
            ERHE_VERIFY(fx >= -1.001f);
            ERHE_VERIFY(fy >= -1.001f);
            ERHE_VERIFY(fz >= -1.001f);
            ERHE_VERIFY(fw >= -1.001f);
            ERHE_VERIFY(fx <= 1.001f);
            ERHE_VERIFY(fy <= 1.001f);
            ERHE_VERIFY(fz <= 1.001f);
            ERHE_VERIFY(fw <= 1.001f);
            int16_t i[4];
            i[0] = float_to_snorm16(fx);
            i[1] = float_to_snorm16(fy);
            i[2] = float_to_snorm16(fz);
            i[3] = float_to_snorm16(fw);
            memcpy(dst, &i[0], 4 * sizeof(int16_t));
            break;
        }

        case Format::format_16_scalar_unorm: {
            const float fx = f_value[0] / scale;
            ERHE_VERIFY(fx <= 1.001f);
            uint16_t ui[1];
            ui[0] = float_to_unorm16(fx);
            memcpy(dst, &ui[0], 1 * sizeof(uint16_t));
            break;
        }
        case Format::format_16_vec2_unorm: {
            const float fx = f_value[0] / scale;
            const float fy = f_value[1] / scale;
            ERHE_VERIFY(fx <= 1.001f);
            ERHE_VERIFY(fy <= 1.001f);
            uint16_t ui[2];
            ui[0] = float_to_unorm16(fx);
            ui[1] = float_to_unorm16(fy);
            memcpy(dst, &ui[0], 2 * sizeof(uint16_t));
            break;
        }
        case Format::format_16_vec3_unorm: {
            const float fx = f_value[0] / scale;
            const float fy = f_value[1] / scale;
            const float fz = f_value[2] / scale;
            ERHE_VERIFY(fx <= 1.001f);
            ERHE_VERIFY(fy <= 1.001f);
            ERHE_VERIFY(fz <= 1.001f);
            uint16_t ui[3];
            ui[0] = float_to_unorm16(fx);
            ui[1] = float_to_unorm16(fy);
            ui[2] = float_to_unorm16(fz);
            memcpy(dst, &ui[0], 3 * sizeof(uint16_t));
            break;
        }
        case Format::format_16_vec4_unorm: {
            const float fx = f_value[0] / scale;
            const float fy = f_value[1] / scale;
            const float fz = f_value[2] / scale;
            const float fw = f_value[3] / scale;
            ERHE_VERIFY(fx <= 1.001f);
            ERHE_VERIFY(fy <= 1.001f);
            ERHE_VERIFY(fz <= 1.001f);
            ERHE_VERIFY(fw <= 1.001f);
            uint16_t ui[4];
            ui[0] = float_to_unorm16(fx);
            ui[1] = float_to_unorm16(fy);
            ui[2] = float_to_unorm16(fz);
            ui[3] = float_to_unorm16(fw);
            memcpy(dst, &ui[0], 4 * sizeof(uint16_t));
            break;
        }

        case Format::format_16_scalar_float: {
            const float fx = f_value[0] / scale;
            uint16_t ui[1];
            ui[0] = glm::packHalf1x16(fx);
            memcpy(dst, &ui[0], 1 * sizeof(uint16_t));
            break;
        }
        case Format::format_16_vec2_float: {
            const float fx = f_value[0] / scale;
            const float fy = f_value[1] / scale;
            uint16_t ui[2];
            ui[0] = glm::packHalf1x16(fx);
            ui[1] = glm::packHalf1x16(fy);
            memcpy(dst, &ui[0], 2 * sizeof(uint16_t));
            break;
        }
        case Format::format_16_vec3_float: {
            const float fx = f_value[0] / scale;
            const float fy = f_value[1] / scale;
            const float fz = f_value[2] / scale;
            uint16_t ui[3];
            ui[0] = glm::packHalf1x16(fx);
            ui[1] = glm::packHalf1x16(fy);
            ui[2] = glm::packHalf1x16(fz);
            memcpy(dst, &ui[0], 3 * sizeof(uint16_t));
            break;
        }
        case Format::format_16_vec4_float: {
            const float fx = f_value[0] / scale;
            const float fy = f_value[1] / scale;
            const float fz = f_value[2] / scale;
            const float fw = f_value[3] / scale;
            uint16_t ui[4];
            ui[0] = glm::packHalf1x16(fx);
            ui[1] = glm::packHalf1x16(fy);
            ui[2] = glm::packHalf1x16(fz);
            ui[3] = glm::packHalf1x16(fw);
            memcpy(dst, &ui[0], 4 * sizeof(uint16_t));
            break;
        }

        case Format::format_packed1010102_vec4_unorm: {
            const uint32_t packed = glm::packUnorm3x10_1x2(
                glm::vec4{f_value[0] / scale, f_value[1] / scale, f_value[2] / scale, f_value[3] / scale}
            );
            memcpy(dst, &packed, sizeof(uint32_t));
            break;
        }
        case Format::format_packed1010102_vec4_bgra_unorm: {
            const uint32_t packed = glm::packUnorm3x10_1x2(
                glm::vec4{f_value[2] / scale, f_value[1] / scale, f_value[0] / scale, f_value[3] / scale}
            );
            memcpy(dst, &packed, sizeof(uint32_t));
            break;
        }
        case Format::format_packed111110_vec3_unorm: {
            // R in the low 11 bits, G in the next 11, B in the high 10
            // (VK_FORMAT_B10G11R11_UFLOAT_PACK32 / MTLPixelFormatRG11B10Float).
            const uint32_t packed = glm::packF2x11_1x10(
                glm::vec3{f_value[0] / scale, f_value[1] / scale, f_value[2] / scale}
            );
            memcpy(dst, &packed, sizeof(uint32_t));
            break;
        }

        case Format::format_32_scalar_float: {
            memcpy(dst, &f_value[0], 1 * sizeof(float));
            break;
        }
        case Format::format_32_vec2_float: {
            memcpy(dst, &f_value[0], 2 * sizeof(float));
            break;
        }
        case Format::format_32_vec3_float: {
            memcpy(dst, &f_value[0], 3 * sizeof(float));
            break;
        }
        case Format::format_32_vec4_float: {
            memcpy(dst, &f_value[0], 4 * sizeof(float));
            break;
        }

        case Format::format_32_scalar_sint: {
            memcpy(dst, &i_value[0], 1 * sizeof(int32_t));
            break;
        }
        case Format::format_32_vec2_sint: {
            memcpy(dst, &i_value[0], 2 * sizeof(int32_t));
            break;
        }
        case Format::format_32_vec3_sint: {
            memcpy(dst, &i_value[0], 3 * sizeof(int32_t));
            break;
        }
        case Format::format_32_vec4_sint: {
            memcpy(dst, &i_value[0], 4 * sizeof(int32_t));
            break;
        }

        case Format::format_32_scalar_uint: {
            memcpy(dst, &ui_value[0], 1 * sizeof(uint32_t));
            break;
        }
        case Format::format_32_vec2_uint: {
            memcpy(dst, &ui_value[0], 2 * sizeof(uint32_t));
            break;
        }
        case Format::format_32_vec3_uint: {
            memcpy(dst, &ui_value[0], 3 * sizeof(uint32_t));
            break;
        }
        case Format::format_32_vec4_uint: {
            memcpy(dst, &ui_value[0], 4 * sizeof(uint32_t));
            break;
        }
        default: {
            ERHE_FATAL("Unsupported path in convert()");
            break;
        }
    }
}

void convert_clamped(const void* src, const Format src_format, void* dst, const Format dst_format)
{
    const std::optional<Value_range> range = get_value_range(dst_format);
    if ((src == nullptr) || (src_format == dst_format) || !range.has_value()) {
        convert(src, src_format, dst, dst_format, 1.0f);
        return;
    }
    float value[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
    convert(src, src_format, &value[0], Format::format_32_vec4_float, 1.0f);
    for (float& component : value) {
        component = std::isnan(component) ? 0.0f : std::clamp(component, range->lowest, range->highest);
    }
    convert(&value[0], Format::format_32_vec4_float, dst, dst_format, 1.0f);
}

} // namespace erhe::dataformat
