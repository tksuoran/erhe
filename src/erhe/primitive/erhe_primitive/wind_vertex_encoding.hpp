#pragma once

#include <glm/glm.hpp>

#include <array>
#include <cstdint>
#include <span>

namespace GEO { class Mesh; }

namespace erhe::primitive {

// The highest wind resonance (Hz) of either level, the leaf w byte's full scale: 4.20 is fitted to branches,
// and a short tuft or twig would buzz and alias. The shader gets it as ERHE_WIND_MAX_BRANCH_RESONANCE.
inline constexpr float c_wind_max_branch_resonance = 4.0f;

// The resonance of a leafy branch of length metres, 2.55 length^-0.59 Hz (Habel 2009, 4.20), at most
// c_wind_max_branch_resonance; 0 for length 0.
[[nodiscard]] auto get_wind_branch_resonance(float length) -> float;

// The 12 byte wind vertex stream (doc/plans/foliage_wind.md D5): three 8-bit unorm vec4.
class Wind_vertex_bytes
{
public:
    std::array<uint8_t, 4> branch_origin{}; // root x, y, z in the wind extent box; w1
    std::array<uint8_t, 4> branch_axis{};   // octahedral direction (2); sqrt(length / extent); phase in turns
    std::array<uint8_t, 4> leaf{};          // leaf x; reserved (0); level 1 flexibility factor; level 1 resonance share
};

// The edge of the smallest cube standing on the node xz plane, centred on +Y, that holds every branch root
// (xyz of branch_origins, y clamped to 0) and is at least the longest branch (length of xyz of branch_axes).
[[nodiscard]] auto compute_wind_extent(std::span<const glm::vec4> branch_origins, std::span<const glm::vec4> branch_axes) -> float;

// The same over the vertices of a mesh that carry the wind attributes (erhe::geometry vertex_wind_*); 0 when none does.
[[nodiscard]] auto compute_wind_extent(const GEO::Mesh& mesh) -> float;

// The largest node-space branch quantities of a mesh as the shader decodes them (encoded against
// compute_wind_extent(mesh)); all 0 when no vertex has a branch.
class Wind_branch_offsets
{
public:
    float max_length   {0.0f}; // the longest branch axis
    float branch_offset{0.0f}; // the largest distance of a vertex on a branch from its axis point (root + axis w1)
    float leaf_offset  {0.0f}; // the largest distance of a vertex with leaf x above 0 from its branch axis line
};
[[nodiscard]] auto compute_wind_branch_offsets(const GEO::Mesh& mesh) -> Wind_branch_offsets;

// True when any vertex of the mesh carries the wind attributes.
[[nodiscard]] auto has_wind_attributes(const GEO::Mesh& mesh) -> bool;

// Encodes the unencoded Geogram values: origin xyz root, w w1; axis xyz tip minus root, w phase in turns;
// leaf x leaf x (0 where the leaf is attached and on wood, 1 at its tip), y reserved (encoded 0), z flexibility
// factor. A zero axis encodes length 0. The leaf w byte is
// the branch's resonance (get_wind_branch_resonance() of the node-space axis length) over c_wind_max_branch_resonance.
[[nodiscard]] auto encode_wind_vertex(const glm::vec4& branch_origin, const glm::vec4& branch_axis, const glm::vec4& leaf, float wind_extent) -> Wind_vertex_bytes;

// Mirrors of the shader decode (res/shaders/erhe_wind.glsl), from bytes.
[[nodiscard]] auto decode_wind_branch_origin(const std::array<uint8_t, 4>& bytes, float wind_extent) -> glm::vec4; // xyz root, w w1
[[nodiscard]] auto decode_wind_branch_axis  (const std::array<uint8_t, 4>& bytes, float wind_extent) -> glm::vec4; // xyz tip - root, w phase
[[nodiscard]] auto decode_wind_leaf         (const std::array<uint8_t, 4>& bytes) -> glm::vec4;                    // leaf x, reserved, flexibility, resonance (Hz)

} // namespace erhe::primitive
