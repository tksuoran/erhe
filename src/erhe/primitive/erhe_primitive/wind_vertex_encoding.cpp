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

auto compute_wind_branch_offsets(const GEO::Mesh& mesh) -> Wind_branch_offsets
{
    const erhe::geometry::Mesh_attributes attributes{mesh};
    const float         extent = compute_wind_extent(mesh);
    Wind_branch_offsets offsets{};
    for (GEO::index_t vertex : mesh.vertices) {
        const std::optional<GEO::vec4f> origin = attributes.vertex_wind_branch_origin.try_get(vertex);
        const std::optional<GEO::vec4f> axis   = attributes.vertex_wind_branch_axis  .try_get(vertex);
        const std::optional<GEO::vec4f> leaf   = attributes.vertex_wind_leaf         .try_get(vertex);
        // As the primitive builder writes it: a missing value is zero.
        const glm::vec4 origin_value = origin.has_value() ? glm::vec4{origin->x, origin->y, origin->z, origin->w} : glm::vec4{0.0f};
        const glm::vec4 axis_value   = axis  .has_value() ? glm::vec4{axis->x,   axis->y,   axis->z,   axis->w  } : glm::vec4{0.0f};
        const glm::vec4 leaf_value   = leaf  .has_value() ? glm::vec4{leaf->x,   leaf->y,   leaf->z,   leaf->w  } : glm::vec4{0.0f};
        const Wind_vertex_bytes bytes = encode_wind_vertex(origin_value, axis_value, leaf_value, extent);
        const glm::vec4 decoded_origin = decode_wind_branch_origin(bytes.branch_origin, extent);
        const glm::vec4 decoded_axis   = decode_wind_branch_axis  (bytes.branch_axis, extent);
        const glm::vec4 decoded_leaf   = decode_wind_leaf         (bytes.leaf);
        const glm::vec3 branch         = glm::vec3{decoded_axis};
        const float     length         = glm::length(branch);
        if (!(length > 0.0f)) {
            continue;
        }
        const GEO::vec3f p      = erhe::geometry::get_pointf(mesh.vertices, vertex);
        const glm::vec3  offset = glm::vec3{p.x, p.y, p.z} - (glm::vec3{decoded_origin} + (branch * decoded_origin.w));
        const float      r      = glm::length(offset);
        offsets.max_length    = std::max(offsets.max_length, length);
        offsets.branch_offset = std::max(offsets.branch_offset, r);
        if (decoded_leaf.x > 0.0f) {
            // The torsion turns the offset about the axis: only its part across the axis moves.
            const glm::vec3 t = branch / length;
            offsets.leaf_offset = std::max(offsets.leaf_offset, glm::length(offset - (glm::dot(offset, t) * t)));
        }
    }
    return offsets;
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
        0u, // reserved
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
        from_unorm8(bytes[1]),
        from_unorm8(bytes[2]),
        c_wind_max_branch_resonance * from_unorm8(bytes[3])
    };
}

} // namespace erhe::primitive
