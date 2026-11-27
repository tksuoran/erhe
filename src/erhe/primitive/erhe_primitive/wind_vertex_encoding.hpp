#pragma once

#include <glm/glm.hpp>

#include <array>
#include <cstdint>
#include <span>

namespace GEO { class Mesh; }

namespace erhe::primitive {

// The 12 byte wind vertex stream (doc/plans/foliage_wind.md D5): three 8-bit unorm vec4.
class Wind_vertex_bytes
{
public:
    std::array<uint8_t, 4> branch_origin{}; // root x, y, z in the wind extent box; w1
    std::array<uint8_t, 4> branch_axis{};   // octahedral direction (2); sqrt(length / extent); phase in turns
    std::array<uint8_t, 4> leaf{};          // leaf x; leaf side; level 1 flexibility factor; reserved
};

// The edge of the smallest cube standing on the node xz plane, centred on +Y, that holds every branch root
// (xyz of branch_origins, y clamped to 0) and is at least the longest branch (length of xyz of branch_axes).
[[nodiscard]] auto compute_wind_extent(std::span<const glm::vec4> branch_origins, std::span<const glm::vec4> branch_axes) -> float;

// The same over the vertices of a mesh that carry the wind attributes (erhe::geometry vertex_wind_*); 0 when none does.
[[nodiscard]] auto compute_wind_extent(const GEO::Mesh& mesh) -> float;

// True when any vertex of the mesh carries the wind attributes.
[[nodiscard]] auto has_wind_attributes(const GEO::Mesh& mesh) -> bool;

// Encodes the unencoded Geogram values: origin xyz root, w w1; axis xyz tip minus root, w phase in turns;
// leaf x leaf x, y side in [-1, 1], z flexibility factor. A zero axis encodes length 0.
[[nodiscard]] auto encode_wind_vertex(const glm::vec4& branch_origin, const glm::vec4& branch_axis, const glm::vec4& leaf, float wind_extent) -> Wind_vertex_bytes;

// Mirrors of the shader decode (res/shaders/erhe_wind.glsl), from bytes.
[[nodiscard]] auto decode_wind_branch_origin(const std::array<uint8_t, 4>& bytes, float wind_extent) -> glm::vec4; // xyz root, w w1
[[nodiscard]] auto decode_wind_branch_axis  (const std::array<uint8_t, 4>& bytes, float wind_extent) -> glm::vec4; // xyz tip - root, w phase
[[nodiscard]] auto decode_wind_leaf         (const std::array<uint8_t, 4>& bytes) -> glm::vec4;                    // x, side, flexibility, 0

} // namespace erhe::primitive
