#pragma once

#include <glm/glm.hpp>

#include <cstdint>

namespace erhe::sdf {

// Integer lattice hash shared by the C++ and GLSL forms (doc/plans/geometry_graph/sdf3d.md D4):
// pcg4d of Jarzynski and Olano, "Hash Functions for GPU Rendering" (JCGT 2020), on (cell, seed).
// Integer math only, so both forms give the same bits on the CPU and every GPU.
[[nodiscard]] inline auto sdf_hash(const glm::ivec3 cell, const int seed) -> glm::uvec4
{
    // Scalars, not glm::uvec4 operators: noise hashes eight cells per octave and sample, and an unoptimized
    // build calls a function per operator.
    std::uint32_t x = (static_cast<std::uint32_t>(cell.x) * 1664525u) + 1013904223u;
    std::uint32_t y = (static_cast<std::uint32_t>(cell.y) * 1664525u) + 1013904223u;
    std::uint32_t z = (static_cast<std::uint32_t>(cell.z) * 1664525u) + 1013904223u;
    std::uint32_t w = (static_cast<std::uint32_t>(seed)   * 1664525u) + 1013904223u;
    x += y * w;
    y += z * x;
    z += x * y;
    w += y * z;
    x ^= (x >> 16u);
    y ^= (y >> 16u);
    z ^= (z >> 16u);
    w ^= (w >> 16u);
    x += y * w;
    y += z * x;
    z += x * y;
    w += y * z;
    return glm::uvec4{x, y, z, w};
}

// Four values in [0, 1): the top 24 bits of each hash word times 2^-24, exact in float.
[[nodiscard]] inline auto sdf_hash_float(const glm::ivec3 cell, const int seed) -> glm::vec4
{
    const glm::uvec4 hash  = sdf_hash(cell, seed);
    constexpr float  scale = 1.0f / 16777216.0f;
    return glm::vec4{
        static_cast<float>(hash.x >> 8u) * scale,
        static_cast<float>(hash.y >> 8u) * scale,
        static_cast<float>(hash.z >> 8u) * scale,
        static_cast<float>(hash.w >> 8u) * scale
    };
}

// The GLSL form of sdf_hash() and sdf_hash_float(); library function name c_sdf_hash_glsl_name.
constexpr const char* c_sdf_hash_glsl_name = "sdf_hash";
constexpr const char* c_sdf_hash_glsl =
    "uvec4 sdf_hash(ivec3 cell, int seed) {\n"
    "    uvec4 v = uvec4(uvec3(cell), uint(seed));\n"
    "    v = v * 1664525u + 1013904223u;\n"
    "    v.x += v.y * v.w;\n"
    "    v.y += v.z * v.x;\n"
    "    v.z += v.x * v.y;\n"
    "    v.w += v.y * v.z;\n"
    "    v ^= (v >> 16u);\n"
    "    v.x += v.y * v.w;\n"
    "    v.y += v.z * v.x;\n"
    "    v.z += v.x * v.y;\n"
    "    v.w += v.y * v.z;\n"
    "    return v;\n"
    "}\n"
    "vec4 sdf_hash_float(ivec3 cell, int seed) {\n"
    "    return vec4(sdf_hash(cell, seed) >> 8u) * (1.0 / 16777216.0);\n"
    "}\n";

} // namespace erhe::sdf
