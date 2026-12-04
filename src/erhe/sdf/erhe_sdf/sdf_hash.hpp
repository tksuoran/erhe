#pragma once

#include <glm/glm.hpp>

#include <cstdint>

namespace erhe::sdf {

// Integer lattice hash shared by the C++ and GLSL forms (doc/plans/geometry_graph/sdf3d.md D4):
// pcg4d of Jarzynski and Olano, "Hash Functions for GPU Rendering" (JCGT 2020), on (cell, seed).
// Integer math only, so both forms give the same bits on the CPU and every GPU.
[[nodiscard]] inline auto sdf_hash(const glm::ivec3 cell, const int seed) -> glm::uvec4
{
    glm::uvec4 v{
        static_cast<std::uint32_t>(cell.x),
        static_cast<std::uint32_t>(cell.y),
        static_cast<std::uint32_t>(cell.z),
        static_cast<std::uint32_t>(seed)
    };
    v = (v * 1664525u) + 1013904223u;
    v.x += v.y * v.w;
    v.y += v.z * v.x;
    v.z += v.x * v.y;
    v.w += v.y * v.z;
    v = v ^ (v >> 16u);
    v.x += v.y * v.w;
    v.y += v.z * v.x;
    v.z += v.x * v.y;
    v.w += v.y * v.z;
    return v;
}

// Four values in [0, 1): the top 24 bits of each hash word times 2^-24, exact in float.
[[nodiscard]] inline auto sdf_hash_float(const glm::ivec3 cell, const int seed) -> glm::vec4
{
    return glm::vec4{sdf_hash(cell, seed) >> 8u} * (1.0f / 16777216.0f);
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
