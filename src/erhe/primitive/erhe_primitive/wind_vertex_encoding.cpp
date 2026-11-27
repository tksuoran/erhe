#include "erhe_primitive/wind_vertex_encoding.hpp"
#include "erhe_geometry/geometry.hpp"

#include <geogram/mesh/mesh.h>

#include <algorithm>
#include <cmath>
#include <optional>

namespace erhe::primitive {

namespace {

[[nodiscard]] auto to_unorm8(const float value) -> uint8_t
{
    return static_cast<uint8_t>(std::lround(std::clamp(value, 0.0f, 1.0f) * 255.0f));
}

[[nodiscard]] auto from_unorm8(const uint8_t value) -> float
{
    return static_cast<float>(value) / 255.0f;
}

// Octahedral mapping of a unit vector to [0, 1]^2 and back.
[[nodiscard]] auto octahedral_encode(const glm::vec3& direction) -> glm::vec2
{
    const glm::vec3 n = direction / (std::abs(direction.x) + std::abs(direction.y) + std::abs(direction.z));
    glm::vec2 p{n.x, n.z};
    if (n.y < 0.0f) {
        p = glm::vec2{
            (1.0f - std::abs(n.z)) * ((n.x >= 0.0f) ? 1.0f : -1.0f),
            (1.0f - std::abs(n.x)) * ((n.z >= 0.0f) ? 1.0f : -1.0f)
        };
    }
    return (0.5f * p) + glm::vec2{0.5f};
}

[[nodiscard]] auto octahedral_decode(const glm::vec2& encoded) -> glm::vec3
{
    const glm::vec2 p = (2.0f * encoded) - glm::vec2{1.0f};
    glm::vec3 n{p.x, 1.0f - std::abs(p.x) - std::abs(p.y), p.y};
    const float t = std::max(-n.y, 0.0f);
    n.x += (n.x >= 0.0f) ? -t : t;
    n.z += (n.z >= 0.0f) ? -t : t;
    return glm::normalize(n);
}

} // anonymous namespace

auto get_wind_branch_resonance(const float length) -> float
{
    if (!(length > 0.0f)) {
        return 0.0f;
    }
    return std::min(2.55f * std::pow(length, -0.59f), c_wind_max_branch_resonance);
}

auto compute_wind_extent(const std::span<const glm::vec4> branch_origins, const std::span<const glm::vec4> branch_axes) -> float
{
    float extent = 0.0f;
    for (const glm::vec4& origin : branch_origins) {
        extent = std::max(extent, 2.0f * std::max(std::abs(origin.x), std::abs(origin.z)));
        extent = std::max(extent, std::max(origin.y, 0.0f));
    }
    for (const glm::vec4& axis : branch_axes) {
        extent = std::max(extent, glm::length(glm::vec3{axis}));
    }
    return extent;
}

auto compute_wind_extent(const GEO::Mesh& mesh) -> float
{
    const erhe::geometry::Mesh_attributes attributes{mesh};
    float extent = 0.0f;
    for (GEO::index_t vertex : mesh.vertices) {
        const std::optional<GEO::vec4f> origin = attributes.vertex_wind_branch_origin.try_get(vertex);
        const std::optional<GEO::vec4f> axis   = attributes.vertex_wind_branch_axis  .try_get(vertex);
        const glm::vec4 origin_value = origin.has_value() ? glm::vec4{origin->x, origin->y, origin->z, origin->w} : glm::vec4{0.0f};
        const glm::vec4 axis_value   = axis  .has_value() ? glm::vec4{axis->x,   axis->y,   axis->z,   axis->w  } : glm::vec4{0.0f};
        extent = std::max(
            extent,
            compute_wind_extent(std::span<const glm::vec4>{&origin_value, 1}, std::span<const glm::vec4>{&axis_value, 1})
        );
    }
    return extent;
}

auto compute_wind_max_branch_length(const GEO::Mesh& mesh) -> float
{
    const erhe::geometry::Mesh_attributes attributes{mesh};
    float max_length = 0.0f;
    for (GEO::index_t vertex : mesh.vertices) {
        const std::optional<GEO::vec4f> axis = attributes.vertex_wind_branch_axis.try_get(vertex);
        if (axis.has_value()) {
            max_length = std::max(max_length, glm::length(glm::vec3{axis->x, axis->y, axis->z}));
        }
    }
    return max_length;
}

auto has_wind_attributes(const GEO::Mesh& mesh) -> bool
{
    const erhe::geometry::Mesh_attributes attributes{mesh};
    for (GEO::index_t vertex : mesh.vertices) {
        if (attributes.vertex_wind_branch_origin.has(vertex) || attributes.vertex_wind_branch_axis.has(vertex) || attributes.vertex_wind_leaf.has(vertex)) {
            return true;
        }
    }
    return false;
}

auto encode_wind_vertex(const glm::vec4& branch_origin, const glm::vec4& branch_axis, const glm::vec4& leaf, const float wind_extent) -> Wind_vertex_bytes
{
    Wind_vertex_bytes bytes{};
    const float inverse_extent = (wind_extent > 0.0f) ? (1.0f / wind_extent) : 0.0f;
    bytes.branch_origin = {
        to_unorm8((branch_origin.x * inverse_extent) + 0.5f),
        to_unorm8(std::max(branch_origin.y, 0.0f) * inverse_extent),
        to_unorm8((branch_origin.z * inverse_extent) + 0.5f),
        to_unorm8(branch_origin.w)
    };
    const glm::vec3 axis      = glm::vec3{branch_axis};
    const float     length    = glm::length(axis);
    const glm::vec2 direction = (length > 0.0f) ? octahedral_encode(axis / length) : glm::vec2{0.5f};
    const float     phase     = branch_axis.w - std::floor(branch_axis.w);
    bytes.branch_axis = {
        to_unorm8(direction.x),
        to_unorm8(direction.y),
        to_unorm8(std::sqrt(length * inverse_extent)),
        to_unorm8(phase)
    };
    bytes.leaf = {
        to_unorm8(leaf.x),
        static_cast<uint8_t>(std::lround((std::clamp(leaf.y, -1.0f, 1.0f) * 127.0f) + 127.0f)),
        to_unorm8(leaf.z),
        to_unorm8(get_wind_branch_resonance(length) / c_wind_max_branch_resonance)
    };
    return bytes;
}

auto decode_wind_branch_origin(const std::array<uint8_t, 4>& bytes, const float wind_extent) -> glm::vec4
{
    return glm::vec4{
        wind_extent * (from_unorm8(bytes[0]) - 0.5f),
        wind_extent * from_unorm8(bytes[1]),
        wind_extent * (from_unorm8(bytes[2]) - 0.5f),
        from_unorm8(bytes[3])
    };
}

auto decode_wind_branch_axis(const std::array<uint8_t, 4>& bytes, const float wind_extent) -> glm::vec4
{
    const glm::vec3 direction = octahedral_decode(glm::vec2{from_unorm8(bytes[0]), from_unorm8(bytes[1])});
    const float     v         = from_unorm8(bytes[2]);
    return glm::vec4{(wind_extent * v * v) * direction, from_unorm8(bytes[3])};
}

auto decode_wind_leaf(const std::array<uint8_t, 4>& bytes) -> glm::vec4
{
    return glm::vec4{
        from_unorm8(bytes[0]),
        ((from_unorm8(bytes[1]) * 255.0f) - 127.0f) / 127.0f,
        from_unorm8(bytes[2]),
        c_wind_max_branch_resonance * from_unorm8(bytes[3])
    };
}

} // namespace erhe::primitive
