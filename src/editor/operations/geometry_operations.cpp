#include "operations/geometry_operations.hpp"
#include "operations/item_insert_remove_operation.hpp"

#include "app_context.hpp"
#include "app_settings.hpp"
#include "geometry_graph/decimate_mesh.hpp"
#include "operations/operation_stack.hpp"
#include "operations/mesh_primitive_swap.hpp"
#include "renderers/lightmap_report.hpp"
#include "tools/selection_tool.hpp"
#include "scene/node_physics.hpp"
#include "scene/node_physics_system.hpp"
#include "scene/scene_root.hpp"

#include "erhe_geometry/geogram_input.hpp"
#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/operation/bake_transform.hpp"
#include "erhe_geometry/operation/conway/ambo.hpp"
#include "erhe_geometry/operation/conway/chamfer3.hpp"
#include "erhe_geometry/operation/conway/dual.hpp"
#include "erhe_geometry/operation/conway/gyro.hpp"
#include "erhe_geometry/operation/conway/join.hpp"
#include "erhe_geometry/operation/conway/kis.hpp"
#include "erhe_geometry/operation/conway/meta.hpp"
#include "erhe_geometry/operation/conway/subdivide.hpp"
#include "erhe_geometry/operation/conway/truncate.hpp"
#include "erhe_geometry/operation/bridge_loops.hpp"
#include "erhe_geometry/operation/connect_vertices.hpp"
#include "erhe_geometry/operation/dissolve.hpp"
#include "erhe_geometry/operation/fill.hpp"
#include "erhe_geometry/operation/flip_facets.hpp"
#include "erhe_geometry/operation/split_components.hpp"
#include "erhe_geometry/operation/csg/difference.hpp"
#include "erhe_geometry/operation/csg/intersection.hpp"
#include "erhe_geometry/operation/csg/union.hpp"
#include "erhe_geometry/operation/generate_frame_field_tangents.hpp"
#include "erhe_geometry/operation/generate_tangents.hpp"
#include "erhe_geometry/operation/make_atlas.hpp"
#include "erhe_geometry/operation/merge_faces.hpp"
#include "erhe_geometry/operation/merge_vertices.hpp"
#include "erhe_geometry/operation/normalize.hpp"
#include "erhe_geometry/operation/remesh.hpp"
#include "erhe_geometry/operation/repair.hpp"
#include "erhe_geometry/operation/subdivide_edges.hpp"
#include "erhe_geometry/operation/reverse.hpp"
#include "erhe_geometry/operation/subdivision/catmull_clark_subdivision.hpp"
#include "erhe_geometry/operation/subdivision/sqrt3_subdivision.hpp"
#include "erhe_geometry/operation/triangulate.hpp"
#include "erhe_physics/icollision_shape.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_scene/scene.hpp"
#include "erhe_utility/bit_helpers.hpp"

#include <fmt/format.h>
#include <glm/glm.hpp>

#include <cmath>
#include <limits>
#include <optional>
#include <shared_mutex>
#include <utility>

using erhe::geometry::to_geo_mat4f;

namespace editor {

Catmull_clark_subdivision_operation::Catmull_clark_subdivision_operation(Mesh_operation_parameters&& context, const uint64_t post_process_flags)
    : Mesh_operation{std::move(context)}
{
    set_description("Catmull_clark");
    make_entries(
        [post_process_flags](
            const erhe::geometry::Geometry& before_geometry,
            erhe::geometry::Geometry&       after_geometry,
            const Mesh_operation_source&    /*source*/,
            const std::set<GEO::index_t>*   selected_facets,
            const erhe::geometry::operation::Geometry_component_selection* remap_source,
            erhe::geometry::operation::Geometry_component_selection*       remap_destination
        ) -> void {
            erhe::geometry::operation::Component_remap remap{remap_source, remap_destination};
            erhe::geometry::operation::catmull_clark_subdivision(before_geometry, after_geometry, selected_facets, &remap, post_process_flags, post_process_flags);
        }
    );
    set_description(fmt::format("Catmull_clark {}", describe_entries()));
}

Sqrt3_subdivision_operation::Sqrt3_subdivision_operation(Mesh_operation_parameters&& context, const uint64_t post_process_flags)
    : Mesh_operation{std::move(context)}
{
    set_description("Sqrt3");
    make_entries(
        [post_process_flags](
            const erhe::geometry::Geometry& before_geometry,
            erhe::geometry::Geometry&       after_geometry,
            const Mesh_operation_source&    /*source*/,
            const std::set<GEO::index_t>*   selected_facets,
            const erhe::geometry::operation::Geometry_component_selection* remap_source,
            erhe::geometry::operation::Geometry_component_selection*       remap_destination
        ) -> void {
            erhe::geometry::operation::Component_remap remap{remap_source, remap_destination};
            erhe::geometry::operation::sqrt3_subdivision(before_geometry, after_geometry, selected_facets, &remap, post_process_flags, post_process_flags);
        }
    );
    set_description(fmt::format("Sqrt3 {}", describe_entries()));
}

Triangulate_operation::Triangulate_operation(Mesh_operation_parameters&& context)
    : Mesh_operation{std::move(context)}
{
    set_description("Triangulate");
    make_entries(erhe::geometry::operation::triangulate);
    set_description(fmt::format("Triangulate {}", describe_entries()));
}

Join_operation::Join_operation(Mesh_operation_parameters&& context)
    : Mesh_operation{std::move(context)}
{
    set_description("Join");
    make_entries(
        [](
            const erhe::geometry::Geometry& before_geometry,
            erhe::geometry::Geometry&       after_geometry,
            const Mesh_operation_source&    /*source*/,
            const std::set<GEO::index_t>*   selected_facets,
            const erhe::geometry::operation::Geometry_component_selection* remap_source,
            erhe::geometry::operation::Geometry_component_selection*       remap_destination
        ) -> void {
            erhe::geometry::operation::Component_remap remap{remap_source, remap_destination};
            erhe::geometry::operation::join(before_geometry, after_geometry, selected_facets, &remap);
        }
    );
    set_description(fmt::format("Join {}", describe_entries()));
}

Kis_operation::Kis_operation(Mesh_operation_parameters&& context, float height)
    : Mesh_operation{std::move(context)}
{
    set_description("Kis");
    make_entries(
        [height](
            const erhe::geometry::Geometry& before_geometry,
            erhe::geometry::Geometry&       after_geometry,
            const Mesh_operation_source&    /*source*/,
            const std::set<GEO::index_t>*   selected_facets,
            const erhe::geometry::operation::Geometry_component_selection* remap_source,
            erhe::geometry::operation::Geometry_component_selection*       remap_destination
        ) -> void {
            erhe::geometry::operation::Component_remap remap{remap_source, remap_destination};
            erhe::geometry::operation::kis(before_geometry, after_geometry, height, selected_facets, &remap);
        }
    );
    set_description(fmt::format("Kis {}", describe_entries()));
}

Subdivide_operation::Subdivide_operation(Mesh_operation_parameters&& context)
    : Mesh_operation{std::move(context)}
{
    set_description("Subdivide");
    make_entries(
        [](
            const erhe::geometry::Geometry& before_geometry,
            erhe::geometry::Geometry&       after_geometry,
            const Mesh_operation_source&    /*source*/,
            const std::set<GEO::index_t>*   selected_facets,
            const erhe::geometry::operation::Geometry_component_selection* remap_source,
            erhe::geometry::operation::Geometry_component_selection*       remap_destination
        ) -> void {
            erhe::geometry::operation::Component_remap remap{remap_source, remap_destination};
            erhe::geometry::operation::subdivide(before_geometry, after_geometry, selected_facets, &remap);
        }
    );
    set_description(fmt::format("Subdivide {}", describe_entries()));
}

Meta_operation::Meta_operation(Mesh_operation_parameters&& context)
    : Mesh_operation{std::move(context)}
{
    set_description("Meta");
    make_entries(
        [](
            const erhe::geometry::Geometry& before_geometry,
            erhe::geometry::Geometry&       after_geometry,
            const Mesh_operation_source&    /*source*/,
            const std::set<GEO::index_t>*   selected_facets,
            const erhe::geometry::operation::Geometry_component_selection* remap_source,
            erhe::geometry::operation::Geometry_component_selection*       remap_destination
        ) -> void {
            erhe::geometry::operation::Component_remap remap{remap_source, remap_destination};
            erhe::geometry::operation::meta(before_geometry, after_geometry, selected_facets, &remap);
        }
    );
    set_description(fmt::format("Meta {}", describe_entries()));
}

Gyro_operation::Gyro_operation(Mesh_operation_parameters&& context, float ratio)
    : Mesh_operation{std::move(context)}
{
    set_description("Gyro");
    make_entries(
        [ratio](
            const erhe::geometry::Geometry& before_geometry,
            erhe::geometry::Geometry&       after_geometry,
            const Mesh_operation_source&    /*source*/,
            const std::set<GEO::index_t>*   selected_facets,
            const erhe::geometry::operation::Geometry_component_selection* remap_source,
            erhe::geometry::operation::Geometry_component_selection*       remap_destination
        ) -> void {
            erhe::geometry::operation::Component_remap remap{remap_source, remap_destination};
            erhe::geometry::operation::gyro(before_geometry, after_geometry, ratio, selected_facets, &remap);
        }
    );
    set_description(fmt::format("Gyro {}", describe_entries()));
}

Chamfer3_operation::Chamfer3_operation(Mesh_operation_parameters&& context, float bevel_ratio)
    : Mesh_operation{std::move(context)}
{
    set_description("Chamfer3");
    make_entries(
        [bevel_ratio](
            const erhe::geometry::Geometry& before_geometry,
            erhe::geometry::Geometry&       after_geometry,
            const Mesh_operation_source&    /*source*/,
            const std::set<GEO::index_t>*   selected_facets,
            const erhe::geometry::operation::Geometry_component_selection* remap_source,
            erhe::geometry::operation::Geometry_component_selection*       remap_destination
        ) -> void {
            erhe::geometry::operation::Component_remap remap{remap_source, remap_destination};
            erhe::geometry::operation::chamfer3(before_geometry, after_geometry, bevel_ratio, selected_facets, &remap);
        }
    );
    set_description(fmt::format("Chamfer3 {}", describe_entries()));
}

Dual_operation::Dual_operation(Mesh_operation_parameters&& context)
    : Mesh_operation{std::move(context)}
{
    set_description("Dual");
    make_entries(erhe::geometry::operation::dual);
    set_description(fmt::format("Dual {}", describe_entries()));
}

Ambo_operation::Ambo_operation(Mesh_operation_parameters&& context)
    : Mesh_operation{std::move(context)}
{
    set_description("Ambo");
    make_entries(erhe::geometry::operation::ambo);
    set_description(fmt::format("Ambo {}", describe_entries()));
}

Truncate_operation::Truncate_operation(Mesh_operation_parameters&& context, float ratio)
    : Mesh_operation{std::move(context)}
{
    set_description("Truncate");
    make_entries(
        [ratio](
            const erhe::geometry::Geometry& before_geometry,
            erhe::geometry::Geometry&       after_geometry,
            const Mesh_operation_source&    /*source*/,
            const std::set<GEO::index_t>*   selected_facets,
            const erhe::geometry::operation::Geometry_component_selection* remap_source,
            erhe::geometry::operation::Geometry_component_selection*       remap_destination
        ) -> void {
            erhe::geometry::operation::Component_remap remap{remap_source, remap_destination};
            erhe::geometry::operation::truncate(before_geometry, after_geometry, ratio, selected_facets, &remap);
        }
    );
    set_description(fmt::format("Truncate {}", describe_entries()));
}

Merge_faces_operation::Merge_faces_operation(Mesh_operation_parameters&& context)
    : Mesh_operation{std::move(context)}
{
    set_description("Merge Faces");
    make_entries(
        [](
            const erhe::geometry::Geometry& before_geometry,
            erhe::geometry::Geometry&       after_geometry,
            const Mesh_operation_source&    /*source*/,
            const std::set<GEO::index_t>*   selected_facets,
            const erhe::geometry::operation::Geometry_component_selection* remap_source,
            erhe::geometry::operation::Geometry_component_selection*       remap_destination
        ) -> void {
            erhe::geometry::operation::Component_remap remap{remap_source, remap_destination};
            erhe::geometry::operation::merge_faces(before_geometry, after_geometry, selected_facets, &remap);
        }
    );
    set_description(fmt::format("Merge Faces {}", describe_entries()));
}

namespace {

[[nodiscard]] auto c_str(const erhe::geometry::Delete_context delete_context) -> const char*
{
    switch (delete_context) {
        case erhe::geometry::Delete_context::vertices:             return "Vertices";
        case erhe::geometry::Delete_context::edges:                return "Edges";
        case erhe::geometry::Delete_context::faces:                return "Faces";
        case erhe::geometry::Delete_context::only_edges_and_faces: return "Only Edges and Faces";
        case erhe::geometry::Delete_context::only_faces:           return "Only Faces";
        default:                                                   return "?";
    }
}

// The selection a delete / dissolve reads for one primitive: the snapshot's
// selection, or an empty one (the primitive is emitted unchanged) when the
// primitive has none.
[[nodiscard]] auto selection_or_empty(
    const erhe::geometry::operation::Geometry_component_selection* remap_source
) -> const erhe::geometry::operation::Geometry_component_selection&
{
    static const erhe::geometry::operation::Geometry_component_selection empty_selection{};
    return (remap_source != nullptr) ? *remap_source : empty_selection;
}

} // anonymous namespace

Delete_components_operation::Delete_components_operation(
    Mesh_operation_parameters&&          context,
    const erhe::geometry::Delete_context delete_context
)
    : Mesh_operation{std::move(context)}
{
    set_description(fmt::format("Delete {}", c_str(delete_context)));
    make_entries(
        [delete_context](
            const erhe::geometry::Geometry& before_geometry,
            erhe::geometry::Geometry&       after_geometry,
            const Mesh_operation_source&    /*source*/,
            const std::set<GEO::index_t>*   /*selected_facets*/,
            const erhe::geometry::operation::Geometry_component_selection* remap_source,
            erhe::geometry::operation::Geometry_component_selection*       remap_destination
        ) -> void {
            erhe::geometry::operation::Component_remap remap{remap_source, remap_destination};
            erhe::geometry::operation::delete_components(before_geometry, after_geometry, selection_or_empty(remap_source), delete_context, &remap);
        }
    );
    set_description(fmt::format("Delete {} {}", c_str(delete_context), describe_entries()));
}

Dissolve_faces_operation::Dissolve_faces_operation(
    Mesh_operation_parameters&&                             context,
    const erhe::geometry::operation::Dissolve_faces_options options
)
    : Mesh_operation{std::move(context)}
{
    set_description("Dissolve Faces");
    make_entries(
        [options](
            const erhe::geometry::Geometry& before_geometry,
            erhe::geometry::Geometry&       after_geometry,
            const Mesh_operation_source&    /*source*/,
            const std::set<GEO::index_t>*   /*selected_facets*/,
            const erhe::geometry::operation::Geometry_component_selection* remap_source,
            erhe::geometry::operation::Geometry_component_selection*       remap_destination
        ) -> void {
            erhe::geometry::operation::Component_remap remap{remap_source, remap_destination};
            erhe::geometry::operation::dissolve_faces(before_geometry, after_geometry, selection_or_empty(remap_source).facets, options, &remap);
        }
    );
    set_description(fmt::format("Dissolve Faces {}", describe_entries()));
}

Dissolve_edges_operation::Dissolve_edges_operation(
    Mesh_operation_parameters&&                             context,
    const erhe::geometry::operation::Dissolve_edges_options options
)
    : Mesh_operation{std::move(context)}
{
    set_description("Dissolve Edges");
    make_entries(
        [options](
            const erhe::geometry::Geometry& before_geometry,
            erhe::geometry::Geometry&       after_geometry,
            const Mesh_operation_source&    /*source*/,
            const std::set<GEO::index_t>*   /*selected_facets*/,
            const erhe::geometry::operation::Geometry_component_selection* remap_source,
            erhe::geometry::operation::Geometry_component_selection*       remap_destination
        ) -> void {
            erhe::geometry::operation::Component_remap remap{remap_source, remap_destination};
            erhe::geometry::operation::dissolve_edges(before_geometry, after_geometry, selection_or_empty(remap_source).edges, options, &remap);
        }
    );
    set_description(fmt::format("Dissolve Edges {}", describe_entries()));
}

Dissolve_vertices_operation::Dissolve_vertices_operation(
    Mesh_operation_parameters&&                                context,
    const erhe::geometry::operation::Dissolve_vertices_options options
)
    : Mesh_operation{std::move(context)}
{
    set_description("Dissolve Vertices");
    make_entries(
        [options](
            const erhe::geometry::Geometry& before_geometry,
            erhe::geometry::Geometry&       after_geometry,
            const Mesh_operation_source&    /*source*/,
            const std::set<GEO::index_t>*   /*selected_facets*/,
            const erhe::geometry::operation::Geometry_component_selection* remap_source,
            erhe::geometry::operation::Geometry_component_selection*       remap_destination
        ) -> void {
            erhe::geometry::operation::Component_remap remap{remap_source, remap_destination};
            erhe::geometry::operation::dissolve_vertices(before_geometry, after_geometry, selection_or_empty(remap_source).vertices, options, &remap);
        }
    );
    set_description(fmt::format("Dissolve Vertices {}", describe_entries()));
}

Dissolve_limited_operation::Dissolve_limited_operation(
    Mesh_operation_parameters&&                               context,
    const erhe::geometry::operation::Dissolve_limited_options options
)
    : Mesh_operation{std::move(context)}
{
    set_description("Limited Dissolve");
    // An empty snapshot means no component selection was active: the whole
    // of every mesh is a candidate. Otherwise a primitive without a selection
    // is left unchanged.
    const bool whole_mesh = m_parameters.component_selection.empty();
    make_entries(
        [options, whole_mesh](
            const erhe::geometry::Geometry& before_geometry,
            erhe::geometry::Geometry&       after_geometry,
            const Mesh_operation_source&    /*source*/,
            const std::set<GEO::index_t>*   /*selected_facets*/,
            const erhe::geometry::operation::Geometry_component_selection* remap_source,
            erhe::geometry::operation::Geometry_component_selection*       remap_destination
        ) -> void {
            erhe::geometry::operation::Component_remap remap{remap_source, remap_destination};
            const erhe::geometry::operation::Geometry_component_selection* selection = whole_mesh ? nullptr : &selection_or_empty(remap_source);
            erhe::geometry::operation::dissolve_limited(before_geometry, after_geometry, selection, options, &remap);
        }
    );
    set_description(fmt::format("Limited Dissolve {}", describe_entries()));
}

namespace {

[[nodiscard]] auto c_str(const erhe::geometry::operation::Merge_type merge_type) -> const char*
{
    switch (merge_type) {
        case erhe::geometry::operation::Merge_type::at_center:   return "at Center";
        case erhe::geometry::operation::Merge_type::at_position: return "at Cursor";
        case erhe::geometry::operation::Merge_type::at_first:    return "at First";
        case erhe::geometry::operation::Merge_type::at_last:     return "at Last";
        case erhe::geometry::operation::Merge_type::collapse:    return "Collapse";
        default:                                                 return "?";
    }
}

} // anonymous namespace

Merge_vertices_operation::Merge_vertices_operation(
    Mesh_operation_parameters&&                             context,
    const erhe::geometry::operation::Merge_vertices_options options,
    const std::optional<glm::vec3>                          world_position
)
    : Mesh_operation{std::move(context)}
{
    set_description(fmt::format("Merge {}", c_str(options.type)));
    make_entries(
        [options, world_position](
            const erhe::geometry::Geometry& before_geometry,
            erhe::geometry::Geometry&       after_geometry,
            const Mesh_operation_source&    source,
            const std::set<GEO::index_t>*   /*selected_facets*/,
            const erhe::geometry::operation::Geometry_component_selection* remap_source,
            erhe::geometry::operation::Geometry_component_selection*       remap_destination
        ) -> void {
            erhe::geometry::operation::Merge_vertices_options entry_options = options;
            if (world_position.has_value()) {
                const glm::vec3 local_position = glm::vec3{source.node_from_world * glm::vec4{world_position.value(), 1.0f}};
                entry_options.position = GEO::vec3f{local_position.x, local_position.y, local_position.z};
            }
            erhe::geometry::operation::Component_remap remap{remap_source, remap_destination};
            erhe::geometry::operation::merge_vertices(before_geometry, after_geometry, selection_or_empty(remap_source), entry_options, &remap);
        }
    );
    set_description(fmt::format("Merge {} {}", c_str(options.type), describe_entries()));
}

Merge_by_distance_operation::Merge_by_distance_operation(
    Mesh_operation_parameters&&                                context,
    const erhe::geometry::operation::Merge_by_distance_options options
)
    : Mesh_operation{std::move(context)}
{
    set_description("Merge by Distance");
    // An empty snapshot means no component selection was active: the whole
    // of every mesh is a candidate. Otherwise a primitive without a selection
    // is left unchanged.
    const bool whole_mesh = m_parameters.component_selection.empty();
    make_entries(
        [options, whole_mesh](
            const erhe::geometry::Geometry& before_geometry,
            erhe::geometry::Geometry&       after_geometry,
            const Mesh_operation_source&    /*source*/,
            const std::set<GEO::index_t>*   /*selected_facets*/,
            const erhe::geometry::operation::Geometry_component_selection* remap_source,
            erhe::geometry::operation::Geometry_component_selection*       remap_destination
        ) -> void {
            erhe::geometry::operation::Component_remap remap{remap_source, remap_destination};
            const erhe::geometry::operation::Geometry_component_selection* selection = whole_mesh ? nullptr : &selection_or_empty(remap_source);
            erhe::geometry::operation::merge_by_distance(before_geometry, after_geometry, selection, options, &remap);
        }
    );
    set_description(fmt::format("Merge by Distance {}", describe_entries()));
}

Subdivide_edges_operation::Subdivide_edges_operation(
    Mesh_operation_parameters&&                              context,
    const erhe::geometry::operation::Subdivide_edges_options options
)
    : Mesh_operation{std::move(context)}
{
    set_description(fmt::format("Subdivide Edges ({} cuts)", options.cuts));
    make_entries(
        [options](
            const erhe::geometry::Geometry& before_geometry,
            erhe::geometry::Geometry&       after_geometry,
            const Mesh_operation_source&    /*source*/,
            const std::set<GEO::index_t>*   /*selected_facets*/,
            const erhe::geometry::operation::Geometry_component_selection* remap_source,
            erhe::geometry::operation::Geometry_component_selection*       remap_destination
        ) -> void {
            const erhe::geometry::operation::Geometry_component_selection& selection = selection_or_empty(remap_source);
            std::set<std::pair<GEO::index_t, GEO::index_t>> edges;
            erhe::geometry::operation::get_selection_edges(before_geometry, selection, edges);
            erhe::geometry::operation::Subdivide_edges_result result;
            erhe::geometry::operation::Component_remap remap{remap_source, remap_destination};
            erhe::geometry::operation::subdivide_edges(before_geometry, after_geometry, edges, options, &result, &remap);
            // The snapshot holds the active mode's set only: edges => edge
            // mode, where the inner edges become the selection.
            const bool edge_mode = !selection.edges.empty();
            if (edge_mode && (remap_destination != nullptr) && !result.inner_edges.empty()) {
                remap_destination->vertices.clear();
                remap_destination->facets.clear();
                remap_destination->edges.clear();
                remap_destination->edges.insert(result.inner_edges.begin(), result.inner_edges.end());
            }
        }
    );
    set_description(fmt::format("Subdivide Edges ({} cuts) {}", options.cuts, describe_entries()));
}

Split_components_operation::Split_components_operation(Mesh_operation_parameters&& context)
    : Mesh_operation{std::move(context)}
{
    set_description("Split");
    make_entries(
        [](
            const erhe::geometry::Geometry& before_geometry,
            erhe::geometry::Geometry&       after_geometry,
            const Mesh_operation_source&    /*source*/,
            const std::set<GEO::index_t>*   /*selected_facets*/,
            const erhe::geometry::operation::Geometry_component_selection* remap_source,
            erhe::geometry::operation::Geometry_component_selection*       remap_destination
        ) -> void {
            const erhe::geometry::operation::Geometry_component_selection& selection = selection_or_empty(remap_source);
            erhe::geometry::operation::Component_remap remap{remap_source, remap_destination};
            // The snapshot holds the active mode's set only: edges => edge
            // mode, where edges holding no complete facet split as edges.
            if (!selection.edges.empty()) {
                std::set<GEO::index_t> facets;
                erhe::geometry::operation::get_selection_facets(before_geometry, selection, facets);
                if (facets.empty()) {
                    erhe::geometry::operation::split_edges(before_geometry, after_geometry, selection.edges, &remap);
                    return;
                }
            }
            erhe::geometry::operation::split_facets(before_geometry, after_geometry, selection, &remap);
        }
    );
    set_description(fmt::format("Split {}", describe_entries()));
}

Rip_vertices_operation::Rip_vertices_operation(
    Mesh_operation_parameters&&                  context,
    const erhe::geometry::operation::Rip_options options,
    const std::optional<glm::vec3>               world_position
)
    : Mesh_operation{std::move(context)}
{
    set_description("Rip");
    make_entries(
        [options, world_position](
            const erhe::geometry::Geometry& before_geometry,
            erhe::geometry::Geometry&       after_geometry,
            const Mesh_operation_source&    source,
            const std::set<GEO::index_t>*   /*selected_facets*/,
            const erhe::geometry::operation::Geometry_component_selection* remap_source,
            erhe::geometry::operation::Geometry_component_selection*       remap_destination
        ) -> void {
            const erhe::geometry::operation::Geometry_component_selection& selection = selection_or_empty(remap_source);
            erhe::geometry::operation::Rip_options entry_options = options;
            if (world_position.has_value()) {
                // Toward the point from the centroid of the torn vertices.
                std::set<GEO::index_t> torn = selection.vertices;
                if (torn.empty()) {
                    for (const std::pair<GEO::index_t, GEO::index_t>& edge : selection.edges) {
                        torn.insert(edge.first);
                        torn.insert(edge.second);
                    }
                }
                const GEO::Mesh& mesh = before_geometry.get_mesh();
                GEO::vec3f centroid{0.0f, 0.0f, 0.0f};
                std::size_t count = 0;
                for (const GEO::index_t vertex : torn) {
                    if (vertex < mesh.vertices.nb()) {
                        centroid += erhe::geometry::get_pointf(mesh.vertices, vertex);
                        ++count;
                    }
                }
                if (count > 0) {
                    centroid = centroid / static_cast<float>(count);
                    const glm::vec3 local_position = glm::vec3{source.node_from_world * glm::vec4{world_position.value(), 1.0f}};
                    entry_options.direction = GEO::vec3f{local_position.x, local_position.y, local_position.z} - centroid;
                }
            }
            erhe::geometry::operation::Component_remap remap{remap_source, remap_destination};
            erhe::geometry::operation::rip_vertices(before_geometry, after_geometry, selection, entry_options, &remap);
        }
    );
    set_description(fmt::format("Rip {}", describe_entries()));
}

Fill_operation::Fill_operation(Mesh_operation_parameters&& context)
    : Mesh_operation{std::move(context)}
{
    set_description("Fill");
    make_entries(
        [](
            const erhe::geometry::Geometry& before_geometry,
            erhe::geometry::Geometry&       after_geometry,
            const Mesh_operation_source&    /*source*/,
            const std::set<GEO::index_t>*   /*selected_facets*/,
            const erhe::geometry::operation::Geometry_component_selection* remap_source,
            erhe::geometry::operation::Geometry_component_selection*       remap_destination
        ) -> void {
            const erhe::geometry::operation::Geometry_component_selection& selection = selection_or_empty(remap_source);
            erhe::geometry::operation::Component_remap remap{remap_source, remap_destination};
            erhe::geometry::operation::fill_selection(before_geometry, after_geometry, selection, nullptr, &remap);
        }
    );
    set_description(fmt::format("Fill {}", describe_entries()));
}

Connect_vertices_operation::Connect_vertices_operation(Mesh_operation_parameters&& context)
    : Mesh_operation{std::move(context)}
{
    set_description("Connect");
    make_entries(
        [](
            const erhe::geometry::Geometry& before_geometry,
            erhe::geometry::Geometry&       after_geometry,
            const Mesh_operation_source&    /*source*/,
            const std::set<GEO::index_t>*   /*selected_facets*/,
            const erhe::geometry::operation::Geometry_component_selection* remap_source,
            erhe::geometry::operation::Geometry_component_selection*       remap_destination
        ) -> void {
            const erhe::geometry::operation::Geometry_component_selection& selection = selection_or_empty(remap_source);
            erhe::geometry::operation::Component_remap remap{remap_source, remap_destination};
            erhe::geometry::operation::connect_selection(before_geometry, after_geometry, selection, &remap);
        }
    );
    set_description(fmt::format("Connect Vertex Path {}", describe_entries()));
}

Bridge_loops_operation::Bridge_loops_operation(
    Mesh_operation_parameters&&                           context,
    const erhe::geometry::operation::Bridge_loops_options options
)
    : Mesh_operation{std::move(context)}
{
    set_description("Bridge Edge Loops");
    make_entries(
        [options](
            const erhe::geometry::Geometry& before_geometry,
            erhe::geometry::Geometry&       after_geometry,
            const Mesh_operation_source&    /*source*/,
            const std::set<GEO::index_t>*   /*selected_facets*/,
            const erhe::geometry::operation::Geometry_component_selection* remap_source,
            erhe::geometry::operation::Geometry_component_selection*       remap_destination
        ) -> void {
            const erhe::geometry::operation::Geometry_component_selection& selection = selection_or_empty(remap_source);
            erhe::geometry::operation::Component_remap remap{remap_source, remap_destination};
            erhe::geometry::operation::bridge_loops(before_geometry, after_geometry, selection, options, nullptr, &remap);
        }
    );
    set_description(fmt::format("Bridge Edge Loops {}", describe_entries()));
}

Flip_facets_operation::Flip_facets_operation(Mesh_operation_parameters&& context)
    : Mesh_operation{std::move(context)}
{
    set_description("Flip Normals");
    make_entries(
        [](
            const erhe::geometry::Geometry& before_geometry,
            erhe::geometry::Geometry&       after_geometry,
            const Mesh_operation_source&    /*source*/,
            const std::set<GEO::index_t>*   /*selected_facets*/,
            const erhe::geometry::operation::Geometry_component_selection* remap_source,
            erhe::geometry::operation::Geometry_component_selection*       remap_destination
        ) -> void {
            std::set<GEO::index_t> facets;
            erhe::geometry::operation::get_selection_facets(before_geometry, selection_or_empty(remap_source), facets);
            erhe::geometry::operation::Component_remap remap{remap_source, remap_destination};
            erhe::geometry::operation::flip_facets(before_geometry, after_geometry, facets, &remap);
        }
    );
    set_description(fmt::format("Flip Normals {}", describe_entries()));
}

Recalculate_normals_operation::Recalculate_normals_operation(
    Mesh_operation_parameters&&                   context,
    const erhe::geometry::operation::Normal_side side
)
    : Mesh_operation{std::move(context)}
{
    const char* const name = (side == erhe::geometry::operation::Normal_side::outside)
        ? "Recalculate Normals Outside"
        : "Recalculate Normals Inside";
    set_description(name);
    // The snapshot is empty outside a mesh component mode: the whole of each
    // selected mesh is recalculated. In a component mode, a primitive
    // without a selection (remap_source nullptr) is left as it is.
    const bool whole_mesh = m_parameters.component_selection.empty();
    make_entries(
        [side, whole_mesh](
            const erhe::geometry::Geometry& before_geometry,
            erhe::geometry::Geometry&       after_geometry,
            const Mesh_operation_source&    /*source*/,
            const std::set<GEO::index_t>*   /*selected_facets*/,
            const erhe::geometry::operation::Geometry_component_selection* remap_source,
            erhe::geometry::operation::Geometry_component_selection*       remap_destination
        ) -> void {
            erhe::geometry::operation::Component_remap remap{remap_source, remap_destination};
            if (whole_mesh) {
                erhe::geometry::operation::recalculate_facet_normals(before_geometry, after_geometry, {}, side, &remap);
                return;
            }
            std::set<GEO::index_t> facets;
            erhe::geometry::operation::get_selection_facets(before_geometry, selection_or_empty(remap_source), facets);
            if (facets.empty()) {
                // Nothing of this primitive is selected: flipping no facet
                // emits it unchanged (the library's empty set would mean the
                // whole mesh).
                erhe::geometry::operation::flip_facets(before_geometry, after_geometry, facets, &remap);
                return;
            }
            erhe::geometry::operation::recalculate_facet_normals(before_geometry, after_geometry, facets, side, &remap);
        }
    );
    set_description(fmt::format("{} {}", name, describe_entries()));
}

Reverse_operation::Reverse_operation(Mesh_operation_parameters&& context)
    : Mesh_operation{std::move(context)}
{
    set_description("Reverse");
    make_entries(erhe::geometry::operation::reverse);
    set_description(fmt::format("Reverse {}", describe_entries()));
}

Normalize_operation::Normalize_operation(Mesh_operation_parameters&& context)
    : Mesh_operation{std::move(context)}
{
    set_description("Normalize");
    make_entries(erhe::geometry::operation::normalize);
    set_description(fmt::format("Normalize {}", describe_entries()));
}

Project_texcoords_operation::Project_texcoords_operation(
    Mesh_operation_parameters&&                             context,
    erhe::geometry::operation::Project_texcoords_parameters parameters
)
    : Mesh_operation{std::move(context)}
{
    set_description("Project texcoords");
    make_entries(
        [parameters](const erhe::geometry::Geometry& source, erhe::geometry::Geometry& destination) {
            erhe::geometry::operation::project_texcoords(source, destination, parameters);
        }
    );
    set_description(fmt::format("Project texcoords {}", describe_entries()));
}

Generate_tangents_operation::Generate_tangents_operation(Mesh_operation_parameters&& context)
    : Mesh_operation{std::move(context)}
{
    set_description("Generate tangents");
    make_entries(erhe::geometry::operation::generate_tangents);
    set_description(fmt::format("Generate tangents {}", describe_entries()));
}

Generate_frame_field_tangents_operation::Generate_frame_field_tangents_operation(Mesh_operation_parameters&& context, float sharp_angle_threshold)
    : Mesh_operation{std::move(context)}
{
    set_description("Generate frame field tangents");
    make_entries(
        [sharp_angle_threshold](const erhe::geometry::Geometry& source, erhe::geometry::Geometry& destination) {
            erhe::geometry::operation::generate_frame_field_tangents(source, destination, static_cast<double>(sharp_angle_threshold));
        }
    );
    set_description(fmt::format("Generate frame field tangents {}", describe_entries()));
}

Bake_transform_operation::Bake_transform_operation(Mesh_operation_parameters&& context)
    : Mesh_operation{std::move(context)}
{
    set_description("Bake transform");
    make_entries(
        [&](
            const erhe::geometry::Geometry& before_geometry,
            erhe::geometry::Geometry&       after_geometry,
            const Mesh_operation_source&    source
        ) -> void
        {
            const glm::mat4 transform = source.transform.value_or(source.world_from_node);
            erhe::geometry::operation::bake_transform(before_geometry, after_geometry, to_geo_mat4f(transform));
        }
    );
    set_description(fmt::format("Bake transform {}", describe_entries()));
}

Repair_operation::Repair_operation(Mesh_operation_parameters&& context)
    : Mesh_operation{std::move(context)}
{
    set_description("Repair");
    make_entries(erhe::geometry::operation::repair);
    set_description(fmt::format("Repair {}", describe_entries()));
}

Weld_operation::Weld_operation(Mesh_operation_parameters&& context)
    : Mesh_operation{std::move(context)}
{
    set_description("Weld");
    make_entries(erhe::geometry::operation::weld);
    set_description(fmt::format("Weld {}", describe_entries()));
}

Remesh_operation::Remesh_operation(Mesh_operation_parameters&& context, unsigned int target_point_count, bool regenerate_attributes)
    : Mesh_operation{std::move(context)}
{
    set_description("Remesh");
    make_entries(
        [target_point_count, regenerate_attributes](const erhe::geometry::Geometry& source, erhe::geometry::Geometry& destination) {
            erhe::geometry::operation::remesh(source, destination, target_point_count, 0.0, regenerate_attributes);
        }
    );
    set_description(fmt::format("Remesh {}", describe_entries()));
}

Anisotropic_remesh_operation::Anisotropic_remesh_operation(Mesh_operation_parameters&& context, unsigned int target_point_count, float anisotropy, bool regenerate_attributes)
    : Mesh_operation{std::move(context)}
{
    set_description("Anisotropic remesh");
    make_entries(
        [target_point_count, anisotropy, regenerate_attributes](const erhe::geometry::Geometry& source, erhe::geometry::Geometry& destination) {
            erhe::geometry::operation::remesh(source, destination, target_point_count, static_cast<double>(anisotropy), regenerate_attributes);
        }
    );
    set_description(fmt::format("Anisotropic remesh {}", describe_entries()));
}

Decimate_operation::Decimate_operation(Mesh_operation_parameters&& context, const erhe::geometry::operation::Decimate_options& options)
    : Mesh_operation{std::move(context)}
{
    set_description("Decimate");
    m_result_process_flags = 0; // decimate_shown_mesh() has finished the mesh, as for the node
    m_result_normal_style  = erhe::primitive::Normal_style::corner_normals;
    make_entries(
        [this, &options](const erhe::geometry::Geometry& source, erhe::geometry::Geometry& destination, const Mesh_operation_source& mesh) {
            const Decimate_outcome outcome = decimate_shown_mesh(source, mesh.normal_style, options, destination);
            if (!outcome.refusal.empty()) {
                set_refused(fmt::format("mesh '{}': {}", mesh.name, outcome.refusal));
                return;
            }
            if (!outcome.warning.empty()) {
                m_notes += fmt::format("{}mesh '{}': {}", m_notes.empty() ? "" : "; ", mesh.name, outcome.warning);
            }
            if (!outcome.is_made) { // a mesh without facets
                destination.copy_with_transform(source, GEO::create_scaling_matrix(1.0f));
            }
        }
    );
    set_description(fmt::format("Decimate {}", describe_entries()));
}

void Decimate_operation::execute(App_context& context)
{
    Mesh_operation::execute(context);
    if (!m_notes.empty() && !is_refused() && context.operation_stack->is_recording()) {
        log_operations->info("Decimate: {}", m_notes);
        context.operation_stack->set_notice(fmt::format("Decimate: {}", m_notes));
    }
}

Smooth_operation::Smooth_operation(Mesh_operation_parameters&& context, unsigned int iterations, float strength, bool regenerate_attributes)
    : Mesh_operation{std::move(context)}
{
    set_description("Smooth");
    make_entries(
        [iterations, strength, regenerate_attributes](const erhe::geometry::Geometry& source, erhe::geometry::Geometry& destination) {
            erhe::geometry::operation::smooth(source, destination, iterations, strength, regenerate_attributes);
        }
    );
    set_description(fmt::format("Smooth {}", describe_entries()));
}

Make_atlas_operation::Make_atlas_operation(
    Mesh_operation_parameters&&                          context,
    std::size_t                                          usage_index,
    float                                                hard_angles_threshold,
    erhe::geometry::operation::Atlas_parameterizer       parameterizer,
    erhe::geometry::operation::Atlas_packer              packer,
    float                                                lightmap_texels_per_meter,
    float                                                chart_gutter_texels,
    float                                                chart_min_side_texels,
    std::unordered_map<const erhe::geometry::Geometry*, std::vector<float>> per_facet_chart_order
)
    : Mesh_operation{std::move(context)}
{
    set_description("Make atlas");
    // make_atlas() takes geogram_lock() internally, only around its
    // Geogram-parameterizer branch - the per-facet branch reaches no Geogram
    // algorithm. Skipping the blanket make_entries() wrap lets per-facet
    // unwraps of different meshes run concurrently on worker threads
    // (Generate Lightmap UVs / Reorder Charts queue one operation per mesh).
    m_callback_requires_geogram_lock = false;
    Lightmap_report* const report = m_parameters.context.lightmap_report;
    make_entries(
        [usage_index, hard_angles_threshold, parameterizer, packer, lightmap_texels_per_meter, chart_gutter_texels, chart_min_side_texels, report, per_facet_chart_order = std::move(per_facet_chart_order)](
            const erhe::geometry::Geometry& source,
            erhe::geometry::Geometry&       destination,
            const Mesh_operation_source&    mesh_source
        ) {
            // Mesh-local density = world density times the node's linear
            // scale (uniform-scale approximation from the 3x3 determinant).
            double density = 0.0;
            if (lightmap_texels_per_meter > 0.0f) {
                const float det = glm::determinant(glm::mat3{mesh_source.world_from_node});
                density = static_cast<double>(lightmap_texels_per_meter) * std::pow(static_cast<double>(std::abs(det)), 1.0 / 3.0);
            }
            const auto order_it = per_facet_chart_order.find(mesh_source.scene_geometry);
            const std::vector<float>* const order_keys = (order_it != per_facet_chart_order.end()) ? &order_it->second : nullptr;
            const std::string& subject = mesh_source.name;
            // Geogram parameterizers (ABF++ & co) throw on assertion
            // failures for degenerate input. Retry once with the per-facet
            // parameterizer, which skips Geogram entirely and cannot throw,
            // so one bad mesh no longer aborts the whole batch unseen -
            // requirement: unwrap failures must surface in the Lightmap
            // window (via Lightmap_report) and UV generation must succeed.
            try {
                erhe::geometry::operation::make_atlas(source, destination, usage_index, static_cast<double>(hard_angles_threshold), parameterizer, packer, density, static_cast<double>(chart_gutter_texels), static_cast<double>(chart_min_side_texels), order_keys);
            } catch (const std::exception& e) {
                if (parameterizer == erhe::geometry::operation::Atlas_parameterizer::per_facet) {
                    if (report != nullptr) {
                        report->add_error(Lightmap_report::Stage::uv_unwrap, subject, e.what());
                    }
                    throw;
                }
                if (report != nullptr) {
                    report->add_warning(
                        Lightmap_report::Stage::uv_unwrap,
                        subject,
                        fmt::format("parameterizer failed ({}); fell back to per-facet unwrap", e.what())
                    );
                }
                try {
                    erhe::geometry::operation::make_atlas(source, destination, usage_index, static_cast<double>(hard_angles_threshold), erhe::geometry::operation::Atlas_parameterizer::per_facet, packer, density, static_cast<double>(chart_gutter_texels), static_cast<double>(chart_min_side_texels), order_keys);
                } catch (const std::exception& retry_error) {
                    if (report != nullptr) {
                        report->add_error(Lightmap_report::Stage::uv_unwrap, subject, retry_error.what());
                    }
                    throw;
                }
            }
        }
    );
    set_description(fmt::format("Make atlas {}", describe_entries()));
}

///

Lattice_deform_operation::Lattice_deform_operation(
    Mesh_operation_parameters&&                            context,
    erhe::geometry::operation::Lattice_deform_parameters&& lattice_parameters,
    const bool                                             auto_fit_cage
)
    : Mesh_operation{std::move(context)}
{
    set_description("Lattice_deform");
    make_entries(
        [parameters = std::move(lattice_parameters), auto_fit_cage](
            const erhe::geometry::Geometry& before_geometry,
            erhe::geometry::Geometry&       after_geometry
        ) mutable -> void {
            if (auto_fit_cage) {
                // Fit the cage to the source geometry's local bounds; pad
                // degenerate axes so the lattice basis stays well defined
                // (same policy as the geometry-graph Lattice node).
                const GEO::MeshVertices& vertices = before_geometry.get_mesh().vertices;
                glm::vec3 cage_min{ std::numeric_limits<float>::max()};
                glm::vec3 cage_max{-std::numeric_limits<float>::max()};
                for (GEO::index_t vertex = 0; vertex < vertices.nb(); ++vertex) {
                    const GEO::vec3f p = erhe::geometry::get_pointf(vertices, vertex);
                    cage_min = glm::min(cage_min, glm::vec3{p.x, p.y, p.z});
                    cage_max = glm::max(cage_max, glm::vec3{p.x, p.y, p.z});
                }
                if (vertices.nb() > 0) {
                    for (int axis = 0; axis < 3; ++axis) {
                        if ((cage_max[axis] - cage_min[axis]) < 1e-4f) {
                            cage_min[axis] -= 0.05f;
                            cage_max[axis] += 0.05f;
                        }
                    }
                    parameters.cage_min = cage_min;
                    parameters.cage_max = cage_max;
                }
            }
            erhe::geometry::operation::lattice_deform(before_geometry, after_geometry, parameters);
        }
    );
    set_description(fmt::format("Lattice_deform {}", describe_entries()));
}

///

Intersection_operation::Intersection_operation(Mesh_operation_parameters&& parameters)
    : Binary_mesh_operation{std::move(parameters), "intersection", [](const erhe::geometry::Geometry& lhs, const erhe::geometry::Geometry& rhs, erhe::geometry::Geometry& result) {
        erhe::geometry::operation::intersection(lhs, rhs, result, erhe::geometry::operation::Boolean_mode::fast);
    }}
{
}
Difference_operation::Difference_operation(Mesh_operation_parameters&& parameters)
    : Binary_mesh_operation{std::move(parameters), "difference", [](const erhe::geometry::Geometry& lhs, const erhe::geometry::Geometry& rhs, erhe::geometry::Geometry& result) {
        erhe::geometry::operation::difference(lhs, rhs, result, erhe::geometry::operation::Boolean_mode::fast);
    }}
{
}
Union_operation::Union_operation(Mesh_operation_parameters&& parameters)
    : Binary_mesh_operation{std::move(parameters), "union", [](const erhe::geometry::Geometry& lhs, const erhe::geometry::Geometry& rhs, erhe::geometry::Geometry& result) {
        erhe::geometry::operation::union_(lhs, rhs, result, erhe::geometry::operation::Boolean_mode::fast);
    }}
{
}

// //

Binary_mesh_operation::Binary_mesh_operation(
    Mesh_operation_parameters&& parameters,
    const char*                 operation_name,
    std::function<void(
        const erhe::geometry::Geometry& lhs,
        const erhe::geometry::Geometry& rhs,
        erhe::geometry::Geometry&       result
    )> operation
)
    : Compound_operation{make_operations(std::move(parameters), operation_name, operation)}
{
}

namespace {

// A compound that is refused through its only child (Compound_operation::execute).
[[nodiscard]] auto make_refused_parameters(const Mesh_operation_parameters& parameters, const char* const reason) -> Compound_operation::Parameters
{
    std::shared_ptr<Mesh_operation> refused = std::make_shared<Mesh_operation>(
        Mesh_operation_parameters{.context = parameters.context, .build_info = parameters.build_info}
    );
    refused->set_refused(reason);
    Compound_operation::Parameters refused_parameters;
    refused_parameters.operations.push_back(std::move(refused));
    return refused_parameters;
}

} // anonymous namespace

auto Binary_mesh_operation::make_operations(
    Mesh_operation_parameters&& parameters,
    const char*                 operation_name,
    std::function<void(
        const erhe::geometry::Geometry& lhs,
        const erhe::geometry::Geometry& rhs,
        erhe::geometry::Geometry&       result
    )> operation
) -> Compound_operation::Parameters
{
    // Inputs come from parameters.items in order (snapshotted synchronously
    // on the main thread by Operations::resolve_operation_items, so the MCP
    // retarget-selection-and-restore pattern is race-free): the first
    // mesh-carrying content node is the target, the rest are tools.
    struct Entry
    {
        std::shared_ptr<erhe::geometry::Geometry> geometry;
        glm::mat4                                 target_from_entry_node;
    };
    std::vector<Entry> lhs_entries;
    std::vector<Entry> rhs_entries;
    std::shared_ptr<erhe::scene::Node>              target_node{};
    std::shared_ptr<erhe::scene::Mesh>              target_mesh{};
    std::vector<std::shared_ptr<erhe::scene::Node>> tool_nodes;
    std::shared_ptr<erhe::primitive::Material>      material{};
    erhe::primitive::Normal_style normal_style = erhe::primitive::Normal_style::none;
    glm::mat4 target_node_from_world = glm::mat4{1};
    erhe::Item_host* item_host = nullptr;

    // The host of the first mesh-carrying content node; the inputs are read under its lock.
    for (const auto& item : parameters.items) {
        const std::shared_ptr<erhe::scene::Node> node = std::dynamic_pointer_cast<erhe::scene::Node>(item);
        if (node && erhe::scene::get_mesh(node.get())) {
            item_host = node->get_item_host();
            break;
        }
    }
    if (item_host == nullptr) {
        return {};
    }
    std::optional<Scene_task_lock> scene_lock{std::in_place, *item_host};
    if (!scene_lock->is_scene_open()) {
        return make_refused_parameters(parameters, "the scene closed before the operation ran");
    }

    for (const auto& item : parameters.items) {
        std::shared_ptr<erhe::scene::Node> node = std::dynamic_pointer_cast<erhe::scene::Node>(item);
        if (!node) {
            continue;
        }
        erhe::scene::Node* raw_node = node.get();
        std::shared_ptr<erhe::scene::Mesh> mesh = erhe::scene::get_mesh(raw_node);
        if (!mesh) {
            continue;
        }

        // All participating nodes share one host (async_for_nodes_with_mesh
        // verified this), so world transforms compose within one world space
        // and the single item_host_mutex lock above is correct.
        glm::mat4 target_from_entry_node;
        const bool is_target = !target_node;
        if (is_target) {
            target_from_entry_node = glm::mat4{1};
            target_node_from_world = raw_node->node_from_world();
            target_node            = node;
            target_mesh            = mesh;
        } else {
            target_from_entry_node = target_node_from_world * raw_node->world_from_node();
            tool_nodes.push_back(node);
        }

        std::vector<Entry>& entries = is_target ? lhs_entries : rhs_entries;
        for (const erhe::scene::Mesh_primitive& mesh_primitive : mesh->get_primitives()) {
            const erhe::primitive::Primitive&                               primitive = *mesh_primitive.primitive.get();
            const std::shared_ptr<erhe::primitive::Primitive_render_shape>& shape     = primitive.render_shape;
            if (!shape) {
                continue;
            }
            const std::shared_ptr<erhe::geometry::Geometry>& geometry = shape->get_geometry();
            if (!geometry) {
                continue;
            }
            // A copy: the main thread edits the scene's geometry in place.
            std::shared_ptr<erhe::geometry::Geometry> geometry_copy = std::make_shared<erhe::geometry::Geometry>();
            {
                const std::shared_lock<std::shared_mutex> content_lock = geometry->lock_content_for_read();
                geometry_copy->copy_with_transform(*geometry, to_geo_mat4f(glm::mat4{1.0f}));
            }
            entries.emplace_back(std::move(geometry_copy), target_from_entry_node);
            if (normal_style == erhe::primitive::Normal_style::none) {
                normal_style = shape->get_normal_style();
            }
            if (!material) {
                material = mesh_primitive.material;
            }
        }
    }

    if (lhs_entries.empty() || rhs_entries.empty()) {
        log_operations->info("CSG {}: need a target mesh node plus at least one tool mesh node", operation_name);
        return {};
    }

    const Mesh_operation::Entry::Version           physics_before    = Mesh_operation::capture_physics(*target_node.get());
    const std::vector<erhe::scene::Mesh_primitive> primitives_before = target_mesh->get_primitives();
    std::vector<std::shared_ptr<erhe::Hierarchy>>  tool_parents;
    tool_parents.reserve(tool_nodes.size());
    for (const std::shared_ptr<erhe::scene::Node>& tool_node : tool_nodes) {
        tool_parents.push_back(tool_node->get_parent().lock());
    }
    // The boolean works on the copies: the main thread does not wait for it.
    scene_lock.reset();

    // Merge inputs into the target's local space and run the boolean. The CSG
    // implementations (and merge) reach Geogram, which must not run
    // concurrently with other Geogram invocations - see geogram_lock().
    std::shared_ptr<erhe::geometry::Geometry> out_geometry = std::make_shared<erhe::geometry::Geometry>(operation_name);
    try {
        const std::lock_guard<std::recursive_mutex> geogram_guard{erhe::geometry::geogram_lock()};
        erhe::geometry::Geometry transformed_lhs{};
        erhe::geometry::Geometry transformed_rhs{};
        for (const Entry& entry : lhs_entries) {
            transformed_lhs.merge_with_transform(*entry.geometry.get(), to_geo_mat4f(entry.target_from_entry_node));
        }
        for (const Entry& entry : rhs_entries) {
            transformed_rhs.merge_with_transform(*entry.geometry.get(), to_geo_mat4f(entry.target_from_entry_node));
        }

        transformed_lhs.get_mesh().vertices.set_double_precision();
        transformed_rhs.get_mesh().vertices.set_double_precision();
        out_geometry->get_mesh().vertices.set_double_precision();
        operation(
            transformed_lhs,
            transformed_rhs,
            *out_geometry.get()
        );

        out_geometry->get_mesh().vertices.set_single_precision();
    } catch (const erhe::geometry::Geogram_input_error& error) {
        return make_refused_parameters(parameters, error.what());
    }

    const uint64_t flags =
        erhe::geometry::Geometry::process_flag_connect |
        erhe::geometry::Geometry::process_flag_build_edges |
        erhe::geometry::Geometry::process_flag_compute_facet_centroids |
        erhe::geometry::Geometry::process_flag_compute_smooth_vertex_normals |
        erhe::geometry::Geometry::process_flag_generate_facet_texture_coordinates;

    out_geometry->process({.flags = flags});

    // If the CSG result is empty (no facets), produce an empty compound operation
    if (out_geometry->get_mesh().facets.nb() == 0) {
        log_operations->info("CSG operation produced empty result geometry");
        return Compound_operation::Parameters{};
    }

    std::shared_ptr<erhe::primitive::Primitive> primitive = std::make_shared<erhe::primitive::Primitive>(out_geometry);
    if (!build_edit_primitive(*primitive, parameters.build_info, normal_style)) {
        return make_refused_parameters(parameters, c_primitive_build_refusal);
    }

    // The result replaces the target mesh's primitives in place; the target
    // keeps its material unless it had none (then the first tool material).
    Mesh_operation::Entry entry{
        .scene_mesh = target_mesh,
        .before = {
            .collision_shape       = physics_before.collision_shape,
            .motion_mode           = physics_before.motion_mode,
            .primitives            = primitives_before,
            .collision_shape_scale = physics_before.collision_shape_scale
        },
        .after = {
            .collision_shape       = physics_before.collision_shape,
            .motion_mode           = physics_before.motion_mode,
            .primitives            = { erhe::scene::Mesh_primitive{primitive, material} },
            .collision_shape_scale = physics_before.collision_shape_scale
        }
    };

    // Rebuild the collision shape from the result (same policy as
    // Mesh_operation::make_entries: convex hull of the new geometry).
    if ((physics_before.motion_mode != erhe::physics::Motion_mode::e_none) && has_physics_world(target_mesh->get_item_host())) {
        GEO::Mesh convex_hull{};
        const bool convex_hull_ok = erhe::geometry::make_convex_hull(out_geometry->get_mesh(), convex_hull);
        if (convex_hull_ok) {
            std::vector<float> coordinates;
            coordinates.resize(convex_hull.vertices.nb() * 3);
            for (GEO::index_t vertex : convex_hull.vertices) {
                const GEO::vec3f p = erhe::geometry::get_pointf(convex_hull.vertices, vertex);
                coordinates[3 * vertex + 0] = p.x;
                coordinates[3 * vertex + 1] = p.y;
                coordinates[3 * vertex + 2] = p.z;
            }
            auto collision_shape = erhe::physics::ICollision_shape::create_convex_hull_shape_shared(
                coordinates.data(),
                static_cast<int>(convex_hull.vertices.nb()),
                static_cast<int>(3 * sizeof(float))
            );
            entry.after.collision_shape       = collision_shape;
            entry.after.collision_shape_scale = glm::vec3{1.0f};
        }
    }

    Mesh_operation_parameters entry_parameters{
        .context    = parameters.context,
        .build_info = parameters.build_info
    };
    entry_parameters.items.push_back(target_node);
    std::shared_ptr<Mesh_operation> mesh_operation = std::make_shared<Mesh_operation>(std::move(entry_parameters));
    mesh_operation->add_entry(std::move(entry));

    Compound_operation::Parameters compound_operation_parameters;
    compound_operation_parameters.operations.push_back(std::move(mesh_operation));
    for (std::size_t i = 0, end = tool_nodes.size(); i < end; ++i) {
        compound_operation_parameters.operations.push_back(
            std::make_shared<Item_insert_remove_operation>(
                Item_insert_remove_operation::Parameters{
                    .context = parameters.context,
                    .item    = tool_nodes[i],
                    .parent  = tool_parents[i],
                    .mode    = Item_insert_remove_operation::Mode::remove
                }
            )
        );
    }

    return compound_operation_parameters;
}

}
