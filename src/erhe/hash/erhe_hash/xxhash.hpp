#pragma once

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>

// Compile-time XXH32 by the xxHash specification 0.2.0 (doc/erhe/hash.md "XXH32").
namespace compiletime_xxhash {

inline constexpr uint32_t prime_1 = 0x9E3779B1u;
inline constexpr uint32_t prime_2 = 0x85EBCA77u;
inline constexpr uint32_t prime_3 = 0xC2B2AE3Du;
inline constexpr uint32_t prime_4 = 0x27D4EB2Fu;
inline constexpr uint32_t prime_5 = 0x165667B1u;

inline constexpr std::size_t lane_size   = 4;
inline constexpr std::size_t lane_count  = 4;
inline constexpr std::size_t stripe_size = lane_size * lane_count;

[[nodiscard]] constexpr auto read_lane(const char* bytes) -> uint32_t
{
    uint32_t lane = 0;
    for (std::size_t i = 0; i < lane_size; ++i) {
        lane |= static_cast<uint32_t>(static_cast<uint8_t>(bytes[i])) << (8 * i); // little-endian on every host
    }
    return lane;
}

[[nodiscard]] constexpr auto xxh32(const char* input, const std::size_t input_length, const uint32_t seed) -> uint32_t
{
    const char* const end = input + input_length;
    const char*       at  = input;

    uint32_t hash = seed + prime_5;
    if (input_length >= stripe_size) {
        std::array<uint32_t, lane_count> accumulators{seed + prime_1 + prime_2, seed + prime_2, seed, seed - prime_1};
        for (; static_cast<std::size_t>(end - at) >= stripe_size; at += stripe_size) {
            for (std::size_t i = 0; i < lane_count; ++i) {
                accumulators[i] = std::rotl(accumulators[i] + (read_lane(at + (i * lane_size)) * prime_2), 13) * prime_1;
            }
        }
        hash = std::rotl(accumulators[0], 1) + std::rotl(accumulators[1], 7) + std::rotl(accumulators[2], 12) + std::rotl(accumulators[3], 18);
    }

    hash += static_cast<uint32_t>(input_length);

    for (; static_cast<std::size_t>(end - at) >= lane_size; at += lane_size) {
        hash = std::rotl(hash + (read_lane(at) * prime_3), 17) * prime_4;
    }
    for (; at != end; ++at) {
        hash = std::rotl(hash + (static_cast<uint8_t>(*at) * prime_5), 11) * prime_1;
    }

    hash = (hash ^ (hash >> 15)) * prime_2;
    hash = (hash ^ (hash >> 13)) * prime_3;
    return hash ^ (hash >> 16);
}

} // namespace compiletime_xxhash

// XXH32 with seed 0 of a string literal, without its terminating zero
template <std::size_t N>
[[nodiscard]] constexpr auto ERHE_HASH(const char (&text)[N]) -> uint32_t
{
    return compiletime_xxhash::xxh32(text, N - 1, 0);
}
