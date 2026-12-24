#pragma once

#include "level/kit_mesh_builder.hpp"

#include "erhe_geometry/geometry.hpp"

#include <geogram/mesh/mesh.h>

#include <bit>
#include <cstdint>
#include <initializer_list>
#include <optional>
#include <vector>

namespace editor::kit_test {

// What a kit mesh builder writes, bit for bit: positions, wind attributes, facets, and per facet and corner attributes.
[[nodiscard]] inline auto get_mesh_bits(GEO::Mesh& mesh) -> std::vector<uint32_t>
{
    std::vector<uint32_t> bits{mesh.vertices.nb(), mesh.facets.nb()};
    const auto add_floats = [&bits](const std::initializer_list<float> values) {
        for (const float value : values) {
            bits.push_back(std::bit_cast<uint32_t>(value));
        }
    };
    for (const GEO::index_t vertex : mesh.vertices) {
        const GEO::vec3f p = erhe::geometry::get_pointf(mesh.vertices, vertex);
        add_floats({p.x, p.y, p.z});
    }
    using erhe::geometry::Attribute_descriptors;
    for (const erhe::geometry::Attribute_descriptor* const descriptor : {&Attribute_descriptors::s_wind_branch_origin, &Attribute_descriptors::s_wind_branch_axis, &Attribute_descriptors::s_wind_leaf}) {
        if (!mesh.vertices.attributes().is_defined(descriptor->present_name)) {
            continue; // reading it would make it
        }
        const erhe::geometry::Attribute_present<GEO::vec4f> wind{mesh.vertices.attributes(), *descriptor};
        for (const GEO::index_t vertex : mesh.vertices) {
            const GEO::vec4f v = wind.try_get(vertex).value_or(GEO::vec4f{0.0f, 0.0f, 0.0f, 0.0f});
            add_floats({v.x, v.y, v.z, v.w});
        }
    }
    const GEO::Attribute<GEO::index_t> slots  {mesh.facets.attributes(), c_kit_slot_attribute};
    const GEO::Attribute<GEO::index_t> kinds  {mesh.facets.attributes(), c_kit_texture_kind_attribute};
    const GEO::Attribute<GEO::vec2f>   periods{mesh.facets.attributes(), c_kit_texture_period_attribute};
    const erhe::geometry::Attribute_present<GEO::vec2f> texcoords{mesh.facet_corners.attributes(), erhe::geometry::Attribute_descriptors::s_texcoord_0};
    const erhe::geometry::Attribute_present<GEO::vec3f> normals  {mesh.facet_corners.attributes(), erhe::geometry::Attribute_descriptors::s_normal};
    for (const GEO::index_t facet : mesh.facets) {
        bits.insert(bits.end(), {mesh.facets.nb_corners(facet), slots[facet], kinds[facet]});
        add_floats({periods[facet].x, periods[facet].y});
        for (const GEO::index_t corner : mesh.facets.corners(facet)) {
            const std::optional<GEO::vec2f> texcoord = texcoords.try_get(corner);
            const std::optional<GEO::vec3f> normal   = normals  .try_get(corner);
            bits.insert(bits.end(), {mesh.facet_corners.vertex(corner), texcoord.has_value() ? 1u : 0u, normal.has_value() ? 1u : 0u});
            if (texcoord.has_value()) {
                add_floats({texcoord->x, texcoord->y});
            }
            if (normal.has_value()) {
                add_floats({normal->x, normal->y, normal->z});
            }
        }
    }
    return bits;
}

} // namespace editor::kit_test
