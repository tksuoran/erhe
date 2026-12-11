#include "level/kit_geometry.hpp"
#include "level/kit_mesh_builder.hpp"
#include "level/kit_shape.hpp"

#include "erhe_geometry/geometry.hpp"

#include <fmt/format.h>
#include <geogram/mesh/mesh.h>
#include <glm/glm.hpp>

#include <cmath>
#include <vector>

namespace editor {

namespace {

// The angle of the facet at its corner, radians.
[[nodiscard]] auto get_corner_angle(const GEO::Mesh& mesh, const GEO::index_t facet, const GEO::index_t local_corner) -> float
{
    const GEO::index_t count    = mesh.facets.nb_vertices(facet);
    const GEO::vec3f   position = erhe::geometry::get_pointf(mesh.vertices, mesh.facets.vertex(facet, local_corner));
    const GEO::vec3f   previous = erhe::geometry::get_pointf(mesh.vertices, mesh.facets.vertex(facet, (local_corner + count - 1) % count));
    const GEO::vec3f   next     = erhe::geometry::get_pointf(mesh.vertices, mesh.facets.vertex(facet, (local_corner + 1) % count));
    return get_kit_corner_angle(
        glm::vec3{previous.x, previous.y, previous.z}, glm::vec3{position.x, position.y, position.z}, glm::vec3{next.x, next.y, next.z}
    );
}

class Vertex_facet
{
public:
    GEO::index_t facet;
    float        weight; // the facet's angle at the vertex: a quad split into two triangles weighs as the quad
};

} // anonymous namespace

// Corner normals averaged over the facets around each vertex within the crease angle of the corner's facet; a corner
// the generator gave a normal (at a hard edge, Kit_mesh_builder::add_hard_edge()) keeps it.
void set_crease_corner_normals(erhe::geometry::Geometry& geometry, const float crease_angle_degrees)
{
    const GEO::Mesh&                 mesh       = geometry.get_mesh();
    erhe::geometry::Mesh_attributes& attributes = geometry.get_attributes();
    const float cos_limit = std::cos(glm::radians(crease_angle_degrees));

    std::vector<GEO::vec3f>                facet_normals(mesh.facets.nb());
    std::vector<std::vector<Vertex_facet>> vertex_facets(mesh.vertices.nb());
    for (const GEO::index_t facet : mesh.facets) {
        facet_normals[facet] = GEO::normalize(erhe::geometry::mesh_facet_normalf(mesh, facet));
        for (GEO::index_t local_corner = 0, end = mesh.facets.nb_vertices(facet); local_corner < end; ++local_corner) {
            vertex_facets[mesh.facets.vertex(facet, local_corner)].push_back(
                Vertex_facet{.facet = facet, .weight = get_corner_angle(mesh, facet, local_corner)}
            );
        }
    }
    for (const GEO::index_t facet : mesh.facets) {
        const GEO::vec3f facet_normal = facet_normals[facet];
        for (const GEO::index_t corner : mesh.facets.corners(facet)) {
            if (attributes.corner_normal.has(corner)) {
                continue;
            }
            GEO::vec3f sum{0.0f, 0.0f, 0.0f};
            for (const Vertex_facet& other : vertex_facets[mesh.facet_corners.vertex(corner)]) {
                if (GEO::dot(facet_normal, facet_normals[other.facet]) >= cos_limit) {
                    sum += other.weight * facet_normals[other.facet];
                }
            }
            attributes.corner_normal.set(corner, (GEO::length(sum) > 0.0f) ? GEO::normalize(sum) : facet_normal);
        }
    }
}

void set_kit_tangents(erhe::geometry::Geometry& geometry, const Kit_tangents tangents)
{
    if (tangents == Kit_tangents::none) {
        return;
    }
    const erhe::geometry::Tangent_method method = (tangents == Kit_tangents::preview)
        ? erhe::geometry::Tangent_method::accumulated
        : erhe::geometry::Tangent_method::mikktspace;
    static_cast<void>(erhe::geometry::compute_mesh_tangents(geometry.get_mesh(), {.texcoord_usage_index = 0, .method = method}));
}

auto get_kit_crease_degrees(const Kit_parameter_values& values) -> float
{
    return (get_kit_shading(values) == Kit_normal_style::smooth) ? c_kit_smooth_crease_angle_degrees : values.get_shape()->hard_edge_angle_degrees;
}

namespace {

void process_kit_geometry(const Kit_parameter_values& values, erhe::geometry::Geometry& geometry, const Kit_tangents tangents)
{
    const Kit_normal_style style = get_kit_shading(values);
    geometry.process(
        {
            .flags =
                erhe::geometry::Geometry::process_flag_connect |
                erhe::geometry::Geometry::process_flag_build_edges |
                erhe::geometry::Geometry::process_flag_generate_facet_texture_coordinates
        }
    );
    if (style != Kit_normal_style::faceted) {
        set_crease_corner_normals(geometry, get_kit_crease_degrees(values));
    } else {
        // A faceted piece shades with its facet normals (polygon normals): the generator's corner normals do not apply.
        geometry.get_attributes().corner_normal.clear();
    }
    set_kit_tangents(geometry, tangents);
}

} // anonymous namespace

// The brush's geometry, hull and triangle mesh collision shape; a thumbnail's one part.
auto make_kit_geometry(const Kit_parameter_values& values, const Kit_tangents tangents) -> std::shared_ptr<erhe::geometry::Geometry>
{
    const Kit_shape_definition& shape = *values.get_shape();
    std::shared_ptr<erhe::geometry::Geometry> geometry = std::make_shared<erhe::geometry::Geometry>(shape.display_name);
    GEO::Mesh& mesh = geometry->get_mesh();
    shape.generator(values, mesh);
    // The parts carry the slots; the whole geometry keeps no kit attribute (the texture kinds serve the checks only).
    for (const char* attribute : {c_kit_slot_attribute, c_kit_texture_kind_attribute}) {
        if (mesh.facets.attributes().is_defined(attribute)) {
            mesh.facets.attributes().delete_attribute_store(attribute);
        }
    }
    process_kit_geometry(values, *geometry.get(), tangents);
    return geometry;
}

auto make_kit_part_geometries(
    const Kit_parameter_values&                             values,
    std::vector<std::shared_ptr<erhe::geometry::Geometry>>& out_parts,
    const Kit_tangents                                      tangents
) -> std::string
{
    const Kit_shape_definition& shape = *values.get_shape();
    out_parts.clear();
    GEO::Mesh mesh{3, true};
    shape.generator(values, mesh);
    std::vector<uint32_t> facet_slots;
    read_kit_facet_slots(mesh, facet_slots);
    for (const uint32_t slot : facet_slots) {
        if (slot >= shape.material_slots.size()) {
            return fmt::format("a facet names slot {}, the shape has {} slots", slot, shape.material_slots.size());
        }
    }
    for (std::size_t slot = 0, end = shape.material_slots.size(); slot < end; ++slot) {
        std::shared_ptr<erhe::geometry::Geometry> part = std::make_shared<erhe::geometry::Geometry>(
            fmt::format("{} {}", shape.display_name, shape.material_slots[slot])
        );
        extract_kit_slot_mesh(mesh, facet_slots, static_cast<uint32_t>(slot), part->get_mesh());
        if (part->get_mesh().facets.nb() == 0) {
            return fmt::format("slot '{}' has no facets", shape.material_slots[slot]);
        }
        process_kit_geometry(values, *part.get(), tangents);
        out_parts.push_back(std::move(part));
    }
    return {};
}

} // namespace editor
