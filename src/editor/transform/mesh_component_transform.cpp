#include "transform/mesh_component_transform.hpp"

#include "operations/amount_limit.hpp"
#include "transform/mesh_component_extrude.hpp"
#include "transform/transform_tool.hpp"

#include "app_context.hpp"
#include "editor_log.hpp"
#include "items.hpp"
#include "config/generated/editor_settings_config.hpp"
#include "config/generated/mesh_transform_mode.hpp"
#include "operations/async_raytrace_kickoff_operation.hpp"
#include "operations/compound_operation.hpp"
#include "operations/fork_geometry_operation.hpp"
#include "operations/mesh_primitive_swap.hpp"
#include "operations/move_mesh_vertices_operation.hpp"
#include "operations/operation.hpp"
#include "operations/operation_stack.hpp"
#include "operations/set_geometry_attribute_operation.hpp"
#include "scene/scene_root.hpp"
#include "scene/viewport_scene_view.hpp"
#include "tools/mesh_component_selection.hpp"
#include "tools/mesh_component_selection_tool.hpp"

#include "erhe_dataformat/vertex_format.hpp"
#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/operation/polygon_limit.hpp"
#include "erhe_item/item_host.hpp"
#include "erhe_math/math_util.hpp"
#include "erhe_primitive/primitive.hpp"
#include "erhe_primitive/primitive_builder.hpp"
#include "erhe_scene/mesh.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_scene/scene.hpp"
#include "erhe_scene_renderer/mesh_memory.hpp"

#include <fmt/format.h>
#include <geogram/mesh/mesh.h>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <utility>

using erhe::geometry::get_pointf;
using erhe::geometry::set_pointf;

namespace editor {

namespace {

[[nodiscard]] auto position_of(const GEO::Mesh& mesh, const GEO::index_t vertex) -> glm::vec3
{
    const GEO::vec3f p = get_pointf(mesh.vertices, vertex);
    return glm::vec3{p.x, p.y, p.z};
}

void write_vertex(erhe::geometry::Geometry& geometry, const GEO::index_t vertex, const glm::vec3& position)
{
    set_pointf(geometry.get_mesh().vertices, vertex, GEO::vec3f{position.x, position.y, position.z});
}

// Map the captured transform mode to how the extrude builder fills move_directions:
// the two normal modes slide along stored per-vertex normals, everything else uses the
// raw gizmo delta.
auto to_extrude_normal_mode(const Mesh_transform_mode mode) -> Extrude_normal_mode
{
    switch (mode) {
        case Mesh_transform_mode::extrude_group_normal:  return Extrude_normal_mode::group;
        case Mesh_transform_mode::extrude_vertex_normal: return Extrude_normal_mode::vertex;
        default:                                         return Extrude_normal_mode::none;
    }
}

// Edge variant: the edge direction is authoritative as local +X, the (blended)
// normal is orthogonalized into local +Y.
auto make_frame_rotation_edge(glm::vec3 edge_dir_ws, glm::vec3 normal_ws) -> glm::quat
{
    const glm::vec3 x = glm::normalize(edge_dir_ws);
    glm::vec3       y = normal_ws - glm::dot(normal_ws, x) * x;
    if (glm::length(y) < 1e-6f) {
        const glm::vec3 fallback = erhe::math::min_axis<float>(x);
        y = fallback - glm::dot(fallback, x) * x;
    }
    y = glm::normalize(y);
    const glm::vec3 z = glm::cross(x, y);
    return glm::quat_cast(glm::mat3{x, y, z});
}

// Derive a world-space orientation for the temp frame from the first live mesh
// component (face / edge / vertex) of the selection, honoring the user's
// normal->+Y, tangent->+X convention. Returns false when no usable component
// exists (the caller then keeps its fallback orientation).
auto compute_selection_frame_rotation(Mesh_component_selection& selection, const float edge_blend, glm::quat& out_rotation) -> bool
{
    const Mesh_component_mode mode = selection.get_mode();
    if (mode == Mesh_component_mode::object) {
        return false;
    }

    for (const Mesh_component_entry& entry : selection.get_entries()) {
        if (!selection.is_live(entry)) {
            continue;
        }
        const std::shared_ptr<erhe::scene::Mesh>        mesh     = entry.mesh.lock();
        const std::shared_ptr<erhe::geometry::Geometry> geometry = entry.geometry.lock();
        if (!mesh || !geometry) {
            continue;
        }
        const erhe::scene::Node* node = mesh.get();
        if (node == nullptr) {
            continue;
        }
        const glm::mat4                        world_from_node = node->world_from_node();
        const glm::mat3                        dir_matrix      = glm::mat3{world_from_node};
        const glm::mat3                        normal_matrix   = glm::transpose(glm::inverse(dir_matrix));
        const GEO::Mesh&                       geo_mesh        = geometry->get_mesh();
        const erhe::geometry::Mesh_attributes& attributes      = geometry->get_attributes();

        // Local-space facet normal: prefer the stored (normalized) attribute, else
        // compute and normalize the area-weighted normal.
        const auto facet_normal_local = [&](const GEO::index_t facet) -> glm::vec3 {
            if (attributes.facet_normal.has(facet)) {
                const GEO::vec3f n = attributes.facet_normal.get(facet);
                return glm::vec3{n.x, n.y, n.z};
            }
            const GEO::vec3f n = erhe::geometry::mesh_facet_normalf(geo_mesh, facet);
            return glm::normalize(glm::vec3{n.x, n.y, n.z});
        };

        switch (mode) {
            case Mesh_component_mode::face: {
                if (entry.facets.empty()) {
                    continue;
                }
                const GEO::index_t facet        = *entry.facets.begin();
                const glm::vec3    normal_local = facet_normal_local(facet);
                glm::vec3          tangent_local{0.0f};
                if (attributes.facet_tangent.has(facet)) {
                    const GEO::vec4f t = attributes.facet_tangent.get(facet);
                    tangent_local = glm::vec3{t.x, t.y, t.z};
                } else {
                    // Fall back to the facet's first edge direction.
                    const GEO::index_t corner_begin = geo_mesh.facets.corners_begin(facet);
                    const GEO::index_t corner_end   = geo_mesh.facets.corners_end(facet);
                    if (corner_begin + 1 < corner_end) {
                        const GEO::index_t v0 = geo_mesh.facet_corners.vertex(corner_begin);
                        const GEO::index_t v1 = geo_mesh.facet_corners.vertex(corner_begin + 1);
                        const GEO::vec3f   p0 = get_pointf(geo_mesh.vertices, v0);
                        const GEO::vec3f   p1 = get_pointf(geo_mesh.vertices, v1);
                        tangent_local = glm::vec3{p1.x - p0.x, p1.y - p0.y, p1.z - p0.z};
                    }
                }
                out_rotation = make_frame_rotation_normal_up(normal_matrix * normal_local, dir_matrix * tangent_local);
                return true;
            }
            case Mesh_component_mode::edge: {
                if (entry.edges.empty()) {
                    continue;
                }
                const Mesh_edge_key edge_key = *entry.edges.begin();
                const GEO::index_t  v0       = edge_key.first;
                const GEO::index_t  v1       = edge_key.second;
                const GEO::vec3f    p0       = get_pointf(geo_mesh.vertices, v0);
                const GEO::vec3f    p1       = get_pointf(geo_mesh.vertices, v1);
                const glm::vec3     edge_dir_local{p1.x - p0.x, p1.y - p0.y, p1.z - p0.z};

                // Blend (nlerp) the normals of the two facets sharing the edge.
                glm::vec3          normal_local{0.0f, 1.0f, 0.0f};
                const GEO::index_t edge = geometry->get_edge(v0, v1);
                if (edge != GEO::NO_EDGE) {
                    const std::span<const GEO::index_t> facets = geometry->get_edge_facets(edge);
                    if (!facets.empty()) {
                        const glm::vec3 n0 = facet_normal_local(facets[0]);
                        const glm::vec3 n1 = (facets.size() >= 2) ? facet_normal_local(facets[1]) : n0;
                        normal_local = glm::normalize(glm::mix(n0, n1, edge_blend));
                    }
                }
                out_rotation = make_frame_rotation_edge(dir_matrix * edge_dir_local, normal_matrix * normal_local);
                return true;
            }
            case Mesh_component_mode::vertex: {
                if (entry.vertices.empty()) {
                    continue;
                }
                const GEO::index_t vertex = *entry.vertices.begin();
                glm::vec3          normal_local{0.0f};
                if (attributes.vertex_normal.has(vertex)) {
                    const GEO::vec3f n = attributes.vertex_normal.get(vertex);
                    normal_local = glm::vec3{n.x, n.y, n.z};
                } else if (attributes.vertex_normal_smooth.has(vertex)) {
                    const GEO::vec3f n = attributes.vertex_normal_smooth.get(vertex);
                    normal_local = glm::vec3{n.x, n.y, n.z};
                } else {
                    // Average the normals of the facets around the vertex.
                    for (const GEO::index_t corner : geometry->get_vertex_corners(vertex)) {
                        normal_local += facet_normal_local(geometry->get_corner_facet(corner));
                    }
                }
                if (glm::length(normal_local) < 1e-6f) {
                    normal_local = glm::vec3{0.0f, 1.0f, 0.0f};
                }

                glm::vec3 tangent_local{0.0f};
                if (attributes.vertex_tangent.has(vertex)) {
                    const GEO::vec4f t = attributes.vertex_tangent.get(vertex);
                    tangent_local = glm::vec3{t.x, t.y, t.z};
                } else {
                    tangent_local = erhe::math::min_axis<float>(glm::normalize(normal_local));
                }
                out_rotation = make_frame_rotation_normal_up(normal_matrix * normal_local, dir_matrix * tangent_local);
                return true;
            }
            case Mesh_component_mode::object:
            default: {
                break;
            }
        }
    }
    return false;
}

// Writes re-sampled corner texcoords into the geometry (the after state of
// each change).
void apply_corner_texcoords(erhe::geometry::Geometry& geometry, const std::vector<Corner_texcoord_change>& changes)
{
    const std::unique_lock<std::shared_mutex> content_lock = geometry.lock_content_for_edit();
    erhe::geometry::Mesh_attributes& attributes = geometry.get_attributes();
    for (const Corner_texcoord_change& change : changes) {
        attributes.corner_texcoord(change.set).set(change.corner, GEO::vec2f{change.after.x, change.after.y});
    }
}

} // anonymous namespace

auto Mesh_component_transform::gather(App_context& context, const Scalar_topology_step* const topology_step) -> bool
{
    m_groups.clear();
    m_geometry_edits.clear();

    Mesh_component_selection* selection = context.mesh_component_selection;
    if (selection == nullptr) {
        return false;
    }
    const Mesh_component_mode mode = selection->get_mode();
    if (!is_topology_edit_mode(mode)) {
        return false; // corner mode moves no points
    }

    selection->prune();
    for (const Mesh_component_entry& entry : selection->get_entries()) {
        if (!selection->is_live(entry)) {
            continue;
        }
        const std::shared_ptr<erhe::scene::Mesh> mesh = entry.mesh.lock();
        const std::size_t                        primitive_index = entry.primitive_index;
        if ((topology_step != nullptr) && ((mesh != topology_step->mesh) || (primitive_index != topology_step->primitive_index))) {
            continue;
        }
        const std::vector<erhe::scene::Mesh_primitive>& primitives = mesh->get_primitives();
        const std::shared_ptr<erhe::primitive::Primitive>& primitive = primitives[primitive_index].primitive;

        // Component editing is only valid when the raytrace/selection geometry is the
        // same object as the render geometry, i.e. there is no separate collision
        // Primitive_shape; otherwise the selection indices address the collision
        // geometry, not the render geometry, and editing would corrupt the mesh.
        if (primitive->collision_shape) {
            continue;
        }
        const std::shared_ptr<erhe::primitive::Primitive_render_shape>& render_shape = primitive->render_shape;
        if (!render_shape) {
            continue;
        }
        // A deferred base variant (load.base_variant on_demand): the edit
        // writes the base vertex buffer, so the primitive is left out until
        // its build (requested here) has committed.
        if (render_shape->is_base_deferred()) {
            request_deferred_base_build(context, mesh, Deferred_base_build::full);
            continue;
        }
        const std::shared_ptr<erhe::geometry::Geometry>& geometry = render_shape->get_geometry();
        if (!geometry || has_pending_mesh_operation(*geometry)) {
            continue;
        }
        const GEO::Mesh& geo_mesh = geometry->get_mesh();

        std::vector<GEO::index_t> vertices;
        switch (mode) {
            case Mesh_component_mode::vertex: {
                for (const GEO::index_t vertex : entry.vertices) {
                    vertices.push_back(vertex);
                }
                break;
            }
            case Mesh_component_mode::edge: {
                for (const Mesh_edge_key& edge : entry.edges) {
                    vertices.push_back(edge.first);
                    vertices.push_back(edge.second);
                }
                break;
            }
            case Mesh_component_mode::face: {
                for (const GEO::index_t facet : entry.facets) {
                    const GEO::index_t corner_begin = geo_mesh.facets.corners_begin(facet);
                    const GEO::index_t corner_end   = geo_mesh.facets.corners_end(facet);
                    for (GEO::index_t corner = corner_begin; corner < corner_end; ++corner) {
                        vertices.push_back(geo_mesh.facet_corners.vertex(corner));
                    }
                }
                break;
            }
            case Mesh_component_mode::object:
            default: {
                break;
            }
        }
        if (vertices.empty()) {
            continue;
        }
        std::sort(vertices.begin(), vertices.end());
        vertices.erase(std::unique(vertices.begin(), vertices.end()), vertices.end());
        if (vertices.empty()) {
            continue;
        }

        Group& group = m_groups.emplace_back();
        group.mesh            = mesh;
        group.primitive_index = primitive_index;
        group.geometry        = geometry;
        group.vertices        = std::move(vertices);
    }

    return !m_groups.empty();
}

auto Mesh_component_transform::update_anchor(App_context& context, Transform_tool_shared& shared) -> bool
{
    if (!gather(context)) {
        shared.component_mode = false;
        shared.entries.clear();
        return false;
    }

    // Combined centroid (world space) over all selected vertices across all groups.
    glm::vec3   centroid_world{0.0f};
    std::size_t count = 0;
    for (const Group& group : m_groups) {
        const std::shared_ptr<erhe::scene::Mesh> mesh = group.mesh.lock();
        if (!mesh) {
            continue;
        }
        const erhe::scene::Node* node = mesh.get();
        if (node == nullptr) {
            continue;
        }
        const glm::mat4  world_from_node = node->world_from_node();
        const GEO::Mesh& geo_mesh        = group.geometry->get_mesh();
        for (const GEO::index_t vertex : group.vertices) {
            const GEO::vec3f p     = get_pointf(geo_mesh.vertices, vertex);
            const glm::vec3  world = glm::vec3{world_from_node * glm::vec4{p.x, p.y, p.z, 1.0f}};
            centroid_world += world;
            ++count;
        }
    }
    if (count == 0) {
        shared.component_mode = false;
        shared.entries.clear();
        return false;
    }
    centroid_world /= static_cast<float>(count);

    // Orientation. In Selection mode the temp frame is derived from the selected
    // component geometry (face normal/tangent, edge direction/blended normal, or
    // vertex normal/tangent). In the other modes the frame keeps the first group's
    // mesh orientation; Reference and Global are resolved uniformly afterwards by
    // Transform_tool_shared::apply_reference_frame() / the gizmo basis.
    glm::quat rotation{1.0f, 0.0f, 0.0f, 0.0f};
    bool      have_rotation = false;
    if (shared.settings.get_reference_mode() == Transform_reference_mode::selection) {
        Mesh_component_selection* selection = context.mesh_component_selection;
        if (selection != nullptr) {
            have_rotation = compute_selection_frame_rotation(*selection, shared.settings.edge_normal_blend, rotation);
        }
    }
    if (!have_rotation) {
        const std::shared_ptr<erhe::scene::Mesh> first_mesh = m_groups.front().mesh.lock();
        if (first_mesh) {
            const erhe::scene::Node* node = first_mesh.get();
            if (node != nullptr) {
                rotation = node->world_from_node_transform().get_rotation();
            }
        }
    }

    shared.world_from_anchor_initial_state.set_trs(centroid_world, rotation, glm::vec3{1.0f});
    shared.entries.clear();
    shared.component_mode = true;
    shared.apply_reference_frame();
    return true;
}

void Mesh_component_transform::begin(App_context& context)
{
    if (!gather(context)) {
        m_active = false;
        return;
    }
    // Capture the transform mode once for the whole gesture. Extrude defers its topology
    // change to the first real move (apply()), like fork-on-edit. All three extrude modes
    // build the same topology (m_extrude); they differ only in how the duplicated vertices
    // then move: plain extrude follows the gizmo delta, the group/vertex normal modes slide
    // each vertex along a stored normal (per-subset average, or its own vertex normal).
    m_transform_mode = (context.editor_settings != nullptr)
        ? context.editor_settings->transform_mode
        : Mesh_transform_mode::move;
    m_extrude = (m_transform_mode == Mesh_transform_mode::extrude) ||
                (m_transform_mode == Mesh_transform_mode::extrude_group_normal) ||
                (m_transform_mode == Mesh_transform_mode::extrude_vertex_normal);
    m_has_edit_state = false;
    // The slide modes take the scalar path: apply() maps the gizmo translation
    // to the slide factor.
    m_scalar = (m_transform_mode == Mesh_transform_mode::edge_slide) ||
               (m_transform_mode == Mesh_transform_mode::vertex_slide);
    if (m_scalar) {
        m_scalar_kind = (m_transform_mode == Mesh_transform_mode::edge_slide)
            ? Scalar_edit_kind::edge_slide
            : Scalar_edit_kind::vertex_slide;
        if (!build_scalar(context, m_scalar_kind, nullptr)) {
            m_scalar = false;
            m_active = false;
            m_groups.clear();
            m_geometry_edits.clear();
            return;
        }
    }
    capture_start();
}

auto Mesh_component_transform::begin_scalar(
    App_context&                      context,
    const Scalar_edit_kind            kind,
    const Scalar_topology_step* const topology_step
) -> bool
{
    if (m_active) {
        return false;
    }
    if (((kind == Scalar_edit_kind::inset) || (kind == Scalar_edit_kind::bevel)) && ((topology_step == nullptr) || topology_step->inset_vertices.empty())) {
        return false;
    }
    if (!gather(context, topology_step)) {
        return false;
    }
    m_transform_mode =
        (kind == Scalar_edit_kind::edge_slide)   ? Mesh_transform_mode::edge_slide   :
        (kind == Scalar_edit_kind::vertex_slide) ? Mesh_transform_mode::vertex_slide :
                                                   Mesh_transform_mode::move;
    m_extrude           = false;
    m_has_edit_state    = false;
    m_scalar            = true;
    m_scalar_kind       = kind;
    m_last_scalar_input = Scalar_input{};
    if (!build_scalar(context, kind, topology_step)) {
        m_scalar = false;
        m_groups.clear();
        m_geometry_edits.clear();
        return false;
    }
    capture_start();

    // A topology step the caller already swapped in: the group runs on the
    // step's primitive, and commit / cancel treat it as an extruded group
    // (one primitive swap from the step's before primitive).
    m_has_topology_step = (topology_step != nullptr);
    m_topology_description.clear();
    m_topology_rebuild = {};
    m_scalar_limit          = Component_edit_limit{};
    m_scalar_limit_depth    = 0.0f;
    m_scalar_is_stop_asked  = false;
    m_scalar_stop_depth     = 0.0f;
    m_scalar_limit_at_depth = {};
    m_scalar_stop_at_limit  = {};
    if (topology_step != nullptr) {
        m_topology_description  = topology_step->description;
        m_topology_mode_before  = topology_step->mode_before;
        m_topology_rebuild      = topology_step->rebuild;
        m_scalar_limit          = topology_step->limit;
        m_scalar_limit_at_depth = topology_step->limit_at_depth;
        m_scalar_stop_at_limit  = topology_step->stop_at_limit;
        for (Group& group : m_groups) {
            group.extruded       = true;
            group.extrude_before = topology_step->before;
            group.extrude_after  = topology_step->after;
        }
    }
    return m_active;
}

void Mesh_component_transform::capture_start()
{
    for (Group& group : m_groups) {
        const std::shared_ptr<erhe::scene::Mesh> mesh = group.mesh.lock();
        erhe::scene::Node* const                 node = mesh ? mesh.get() : nullptr;
        group.before_local.clear();
        if (node == nullptr) {
            continue;
        }
        group.world_from_node = node->world_from_node();
        group.node_from_world = node->node_from_world();
        group.before_bounding_box = erhe::math::Aabb{};
        group.before_joint_bounding_boxes.clear();
        {
            const std::vector<erhe::scene::Mesh_primitive>& primitives = mesh->get_primitives();
            if ((group.primitive_index < primitives.size()) && primitives[group.primitive_index].primitive && primitives[group.primitive_index].primitive->render_shape) {
                const erhe::primitive::Buffer_mesh& buffer_mesh = primitives[group.primitive_index].primitive->render_shape->get_renderable_mesh();
                group.before_bounding_box = buffer_mesh.bounding_box;
                group.before_joint_bounding_boxes.assign(buffer_mesh.joint_bounding_boxes.begin(), buffer_mesh.joint_bounding_boxes.end());
            }
        }
        const GEO::Mesh& geo_mesh = group.geometry->get_mesh();
        group.before_local.reserve(group.vertices.size());
        for (const GEO::index_t vertex : group.vertices) {
            const GEO::vec3f p = get_pointf(geo_mesh.vertices, vertex);
            group.before_local.push_back(glm::vec3{p.x, p.y, p.z});
        }
    }
    m_active = true;

    // Requirement 11: the edit starts here, so the optimized variant goes now -
    // not at the first GPU write - and an optimization hold keeps any
    // concurrently finishing build from publishing a pre-edit variant
    // mid-drag. commit() releases the holds; the commit operations' primitive
    // rebuild is what brings the variant back.
    for (Group& group : m_groups) {
        group.begin_hold();
    }
}

auto Mesh_component_transform::apply(App_context& context, Transform_tool_shared& shared, const glm::mat4& updated_world_from_anchor) -> glm::mat4
{
    if (!m_active || is_geometry_replaced()) { // replaced: the cancel is on its way
        return updated_world_from_anchor;
    }
    const glm::mat4 world_delta = updated_world_from_anchor * shared.world_from_anchor_initial_state.get_inverse_matrix();
    // A release where the gizmo started changes nothing, whatever rounding makes of the delta far from the origin.
    const bool      moved       = is_resolved_travel(world_delta, shared.world_from_anchor_initial_state.get_matrix(), updated_world_from_anchor);

    // Slide transform modes: the gizmo translation drives the scalar path (the
    // rotation and scale of the gizmo delta do not apply to a slide).
    if (m_scalar) {
        const glm::vec3 translation{world_delta[3]};
        Scalar_input    input{};
        input.factor = moved ? factor_from_translation(translation) : 0.0f;
        apply_scalar(context, input);
        return updated_world_from_anchor;
    }

    // Pre-pass on the first real move: trigger the deferred topology change (extrude) or
    // geometry isolation (fork) for every group BEFORE moving any vertices.
    //
    // Extrude-on-first-move: the first time the user actually moves, build an extruded
    // copy of the geometry (duplicate the selection boundary, bridge with new faces) and
    // redirect this group to move the duplicated vertices. Extrude inherently isolates
    // this instance (a new geometry copy), so it supersedes the fork path. A click
    // without dragging keeps `moved` false and never extrudes.
    //
    // Otherwise fork-on-first-move: if fork mode is on and this group's geometry is
    // shared by another mesh, deep-copy the geometry onto a new primitive for THIS mesh
    // only - BEFORE touching any positions - so the other instances never move.
    //
    // Doing the whole fleet up front (rather than lazily inside the move loop) lets the
    // extrude-normal amount below see every group's per-vertex move directions.
    const bool along_normal = (to_extrude_normal_mode(m_transform_mode) != Extrude_normal_mode::none);
    if (moved && m_geometry_edits.empty()) {
        if (m_extrude) {
            for (Group& group : m_groups) {
                const std::shared_ptr<erhe::scene::Mesh> mesh = group.mesh.lock();
                if (!mesh || !group.geometry) {
                    continue;
                }
                if (group.before_local.size() != group.vertices.size()) {
                    continue;
                }
                if (!group.extruded) {
                    extrude_group(context, group);
                }
            }
        } else {
            fork_shared_groups(context);
        }
        if (is_geometry_replaced()) {
            return updated_world_from_anchor; // a group refused
        }
        begin_live_writes(context);
    }
    if (m_geometry_edits.empty()) {
        return updated_world_from_anchor; // nothing has moved yet
    }

    // Extrude (Group/Vertex Normal): the gizmo no longer transforms the vertices directly.
    // Instead each vertex slides along its own (world-space) normal by a single scalar
    // amount derived from the drag - the gizmo translation projected onto the overall
    // average move direction (falling back to the anchor frame's up axis when the per-vertex
    // normals cancel, e.g. a closed surface in Vertex Normal mode). A dedicated gizmo mode
    // will refine this mapping later.
    float     amount = 0.0f;
    glm::vec3 reference{0.0f};
    if (along_normal && moved) {
        for (const Group& group : m_groups) {
            for (const glm::vec3& direction : group.move_directions) {
                reference += direction;
            }
        }
        if (glm::length(reference) < 1e-6f) {
            reference = glm::vec3{shared.world_from_anchor_initial_state.get_matrix() * glm::vec4{0.0f, 1.0f, 0.0f, 0.0f}};
        }
        if (glm::length(reference) > 1e-6f) {
            reference = glm::normalize(reference);
            const glm::vec3 translation{world_delta[3]};
            amount = glm::dot(translation, reference);
        }
    }
    // Faces along their normals by the library: a distance per group, stopped at the limit, and the gizmo stops with it.
    glm::mat4 world_from_anchor = updated_world_from_anchor;
    if (std::any_of(m_groups.begin(), m_groups.end(), [](const Group& group) { return group.normal_extrude.has_value(); })) {
        const float taken = limit_normal_extrude(amount);
        world_from_anchor[3] -= glm::vec4{(amount - taken) * reference, 0.0f};
    }

    for (Group& group : m_groups) {
        const std::shared_ptr<erhe::scene::Mesh> mesh = group.mesh.lock();
        if (!mesh || !group.geometry) {
            continue;
        }
        if (group.before_local.size() != group.vertices.size()) {
            continue;
        }
        // The normal modes slide along stored per-vertex world normals; everything else
        // applies the raw gizmo delta. (move_directions is only populated/parallel after
        // a successful extrude_group; a failed extrude falls back to the delta path.)
        const bool use_normal = along_normal && (group.move_directions.size() == group.vertices.size());
        const bool by_library = group.normal_extrude.has_value() && (group.normal_extrude->directions.size() == group.vertices.size());

        const std::unique_lock<std::shared_mutex> content_lock = group.geometry->lock_content_for_edit();
        for (std::size_t i = 0, end = group.vertices.size(); i < end; ++i) {
            const GEO::index_t vertex = group.vertices[i];
            // When the gizmo has not moved, write the exact captured start position.
            // Going through the world round-trip with an identity delta would perturb
            // the position by a float ULP, which (before a fork) would leave a tiny
            // un-revertable change on the shared geometry, and would not exactly
            // restore a drag dragged back to the start.
            glm::vec3 local_after = group.before_local[i];
            if (by_library) {
                // The place extrude_faces() gives the vertex at this distance, to the bit.
                const float distance = group.normal_extrude->distance;
                if (distance != 0.0f) {
                    const GEO::vec3& direction = group.normal_extrude->directions[i];
                    local_after = glm::vec3{glm::dvec3{group.before_local[i]} + (static_cast<double>(distance) * glm::dvec3{direction.x, direction.y, direction.z})};
                }
            } else if (moved) {
                const glm::vec3 world_before = glm::vec3{group.world_from_node * glm::vec4{group.before_local[i], 1.0f}};
                glm::vec3       world_after;
                if (use_normal) {
                    world_after = world_before + (amount * group.move_directions[i]);
                } else {
                    world_after = glm::vec3{world_delta * glm::vec4{world_before, 1.0f}};
                }
                local_after = glm::vec3{group.node_from_world * glm::vec4{world_after, 1.0f}};
            }
            write_vertex(*group.geometry.get(), vertex, local_after);
        }
    }
    // At the start position the stored frames come back exactly.
    write_live_state(context, moved ? erhe::geometry::Frame_carry_state::after : erhe::geometry::Frame_carry_state::before);
    return world_from_anchor;
}

void Mesh_component_transform::commit(App_context& context)
{
    if (!m_active) {
        return;
    }
    if (is_geometry_replaced() || context.operation_stack->refuse_during_play("Mesh component edit")) {
        cancel(context);
        return;
    }
    // An extrude dragged back to its start has walls without area alone: nothing to commit.
    const bool is_extruded = std::any_of(m_groups.begin(), m_groups.end(), [](const Group& group) { return group.extruded; });
    if (m_extrude && is_extruded && std::none_of(m_groups.begin(), m_groups.end(), [this](const Group& group) { return has_moved_vertex(group); })) {
        cancel(context);
        return;
    }
    // An inset of thickness and depth 0 and a bevel of 0 change nothing.
    if (m_has_topology_step && m_topology_rebuild && (m_last_scalar_input.factor == 0.0f) && (m_last_scalar_input.depth == 0.0f)) {
        cancel(context);
        return;
    }
    m_active = false;
    const bool scalar = m_scalar;
    m_scalar = false;
    const bool        topology_step        = m_has_topology_step;
    const std::string topology_description = m_topology_description;
    m_has_topology_step = false;
    const std::function<Scalar_rebuild(const Scalar_input&)> topology_rebuild = std::move(m_topology_rebuild);
    m_topology_rebuild      = {};
    m_scalar_limit_at_depth = {};
    m_scalar_stop_at_limit  = {};

    // Release the optimization holds begin() took (transferred by fork /
    // extrude), one per group, before the commit operations run - their
    // rebuild swaps in a fresh Primitive whose optimized variant must be
    // publishable.
    for (Group& group : m_groups) {
        group.end_hold();
    }

    std::vector<std::shared_ptr<Operation>> operations;
    std::vector<bool>                       is_operation_made(m_geometry_edits.size(), false);
    bool                                    is_step_refused{false};
    for (Group& group : m_groups) {
        const std::shared_ptr<erhe::scene::Mesh> mesh = group.mesh.lock();
        if (!mesh || !group.geometry || group.vertices.empty()) {
            continue;
        }
        if (group.before_local.size() != group.vertices.size()) {
            continue;
        }
        const std::vector<erhe::scene::Mesh_primitive>& primitives = mesh->get_primitives();
        if ((group.primitive_index >= primitives.size()) || !primitives[group.primitive_index].primitive) {
            continue;
        }
        const erhe::primitive::Primitive& primitive = *primitives[group.primitive_index].primitive.get();
        if (!primitive.render_shape) {
            continue;
        }

        // A topology step with a rebuild (inset, bevel): the step re-run with the final values and
        // its clamp replaces the edited geometry, and the selection is what its remap leaves.
        bool rebuilt = false;
        if (group.extruded && topology_step && topology_rebuild) {
            const Scalar_rebuild made = topology_rebuild(m_last_scalar_input);
            if (made.geometry) {
                if (context.mesh_component_selection != nullptr) {
                    context.mesh_component_selection->set_after_operation(mesh, group.primitive_index, made.geometry, made.vertices, made.facets, made.edges);
                }
                group.geometry = made.geometry;
                rebuilt        = true;
            } else {
                log_trs_tool->warn("{}: the rebuild failed; committing the edited geometry", topology_description);
            }
        }

        // Per group: a skinned mesh keeps its joint streams through the rebuild.
        const erhe::primitive::Build_info build_info = make_geometry_edit_build_info(context, *mesh);

        // Extruded group: the topology changed, so an in-place vertex move can't be
        // undone back to the original. The live writes left the final positions and frames
        // in the geometry: rebuild a clean primitive, and queue a primitive swap (before = original
        // geometry, after = extruded geometry) - undo removes the extrusion entirely.
        if (group.extruded) {
            std::set<GEO::index_t> committed_facets; // of a commit that is another Geometry than the drag's
            if (rebuilt) {
                // The rebuild interpolated every attribute and computed the
                // normals itself.
            } else if (topology_step) {
                // A slide after a topology step (loop cut): the corner
                // texcoords around the slid vertices are re-sampled into the
                // geometry itself. An unmoved cut keeps the normals the step
                // interpolated.
                std::vector<Corner_texcoord_change> corner_texcoords;
                if (group.geometry_edit.has_value()) {
                    collect_corrected_texcoords(m_geometry_edits[group.geometry_edit.value()], corner_texcoords);
                }
                apply_corner_texcoords(*group.geometry, corner_texcoords);
                if (has_moved_vertex(group)) {
                    finalize_extrude_normals(*group.geometry);
                }
            } else if (group.normal_extrude.has_value()) {
                group.geometry = commit_normal_extrude_group(group, primitive.render_shape->get_normal_style(), committed_facets);
            } else if (group.extrude_walls.has_value()) {
                finish_extrude_walls(*group.geometry, group.extrude_walls.value());
                group.extrude_walls.reset();
            } else {
                finalize_extrude_normals(*group.geometry);
            }
            std::shared_ptr<erhe::primitive::Primitive> after_primitive = std::make_shared<erhe::primitive::Primitive>(group.geometry);
            after_primitive->lod_settings = primitive.lod_settings; // the edit keeps the LOD request
            if (!build_edit_primitive(*after_primitive, build_info, primitive.render_shape->get_normal_style())) {
                // The mesh takes back what it had before the extrusion.
                context.operation_stack->note_refusal(fmt::format("Extrude refused: {}", c_primitive_build_refusal));
                group.geometry = primitive.render_shape->get_geometry_const();
                group.end_cancelled(context, &group.extrude_before);
                group.extrude_after = {}; // the last reference: the selection entry of the dropped Geometry expires
                is_step_refused = true;
                continue;
            }
            group.extrude_after.primitive = after_primitive;
            if (group.normal_extrude.has_value() && (context.mesh_component_selection != nullptr)) {
                context.mesh_component_selection->set_after_operation(mesh, group.primitive_index, group.geometry, std::set<GEO::index_t>{}, committed_facets, std::set<Mesh_edge_key>{});
            }

            const std::string description =
                topology_step                                                    ? topology_description                    :
                (m_transform_mode == Mesh_transform_mode::extrude_group_normal)  ? std::string{"Extrude (Group Normal)"}  :
                (m_transform_mode == Mesh_transform_mode::extrude_vertex_normal) ? std::string{"Extrude (Vertex Normal)"} :
                                                                                   std::string{"Extrude"};
            operations.push_back(
                std::make_shared<Fork_geometry_operation>(
                    Fork_geometry_operation::Parameters{
                        .mesh            = mesh,
                        .primitive_index = group.primitive_index,
                        .before          = group.extrude_before,
                        .after           = group.extrude_after,
                        .description     = description
                    }
                )
            );
            continue;
        }

        // Record the fork (if this group forked) so it is undoable - even if the
        // subsequent move turns out to be a no-op (dragged out and back). Queued
        // before the Move op so undo reverts the move first, then un-forks.
        if (group.forked) {
            operations.push_back(group.make_fork_operation());
        }

        // One operation per Geometry: its first group makes it.
        if (group.geometry_edit.has_value() && !is_operation_made[group.geometry_edit.value()]) {
            const Geometry_edit& edit = m_geometry_edits[group.geometry_edit.value()];
            is_operation_made[group.geometry_edit.value()] = true;
            std::vector<glm::vec3> after_local;
            after_local.reserve(edit.vertices.size());
            for (const GEO::index_t vertex : edit.vertices) {
                after_local.push_back(position_of(edit.geometry->get_mesh(), vertex));
            }
            // Queue the move only if something actually moved (a forked-but-unmoved group
            // still records its Fork op above). A slide also carries the corner texcoords
            // re-interpolated at the slid positions (doc/editor/transform.md "Scalar edits").
            if (after_local != edit.before_local) {
                std::vector<Corner_texcoord_change> corner_texcoords;
                std::string                         description;
                if (scalar) {
                    collect_corrected_texcoords(edit, corner_texcoords);
                    description = (m_scalar_kind == Scalar_edit_kind::edge_slide) ? "Edge Slide" : "Vertex Slide";
                }
                operations.push_back(
                    std::make_shared<Move_mesh_vertices_operation>(
                        Move_mesh_vertices_operation::Parameters{
                            .mesh             = mesh,
                            .primitive_index  = group.primitive_index,
                            .geometry         = edit.geometry,
                            .vertices         = edit.vertices,
                            .after_positions  = std::move(after_local),
                            .build_info       = build_info,
                            .corner_texcoords = std::move(corner_texcoords),
                            .description      = std::move(description)
                        }
                    )
                );
            }
        }
    }

    // The operations apply the moves; their undo restores the primitives as they
    // were before the drag, so the drag's writes into them go back first.
    revert_live_writes(context);

    if (operations.empty()) {
        // Every group was refused: the mode the topology step switched goes back, as in a cancel.
        if (is_step_refused && topology_step && (context.mesh_component_selection != nullptr)) {
            context.mesh_component_selection->set_mode(m_topology_mode_before);
        }
        return;
    }
    if (operations.size() == 1) {
        context.operation_stack->queue(operations.front());
    } else {
        context.operation_stack->queue(
            std::make_shared<Compound_operation>(
                Compound_operation::Parameters{.operations = std::move(operations)}
            )
        );
    }
}

void Mesh_component_transform::begin_live_writes(App_context& context)
{
    if (!m_geometry_edits.empty()) {
        return;
    }
    for (Group& group : m_groups) {
        if (!group.geometry || (group.before_local.size() != group.vertices.size())) {
            continue;
        }
        const auto i = std::find_if(
            m_geometry_edits.begin(), m_geometry_edits.end(),
            [&group](const Geometry_edit& edit) { return edit.geometry == group.geometry; }
        );
        group.geometry_edit = static_cast<std::size_t>(i - m_geometry_edits.begin());
        Geometry_edit& edit = (i != m_geometry_edits.end()) ? *i : m_geometry_edits.emplace_back();
        edit.geometry    = group.geometry;
        edit.is_extruded = edit.is_extruded || group.extruded;
        if (group.normal_extrude.has_value()) {
            edit.first_wall_facet = group.normal_extrude->source->get_mesh().facets.nb();
        }
        edit.vertices.insert(edit.vertices.end(), group.vertices.begin(), group.vertices.end());
    }
    for (Geometry_edit& edit : m_geometry_edits) {
        std::sort(edit.vertices.begin(), edit.vertices.end());
        edit.vertices.erase(std::unique(edit.vertices.begin(), edit.vertices.end()), edit.vertices.end());
        edit.before_local.reserve(edit.vertices.size());
        for (const GEO::index_t vertex : edit.vertices) {
            edit.before_local.push_back(position_of(edit.geometry->get_mesh(), vertex));
        }
        edit.frames.capture(*edit.geometry.get(), edit.vertices);
        for (const erhe::geometry::Frame_carry::Element& element : edit.frames.get_corners()) {
            edit.corners.push_back(element.index);
        }
    }
    for (Group& group : m_groups) {
        const std::shared_ptr<erhe::primitive::Primitive_render_shape> render_shape = group.get_render_shape();
        const bool is_written = std::any_of(m_groups.begin(), m_groups.end(), [&render_shape](const Group& other) { return other.live_render_shape == render_shape; });
        if (!group.geometry_edit.has_value() || !render_shape || is_written) {
            continue;
        }
        // The optimized variant is dropped while begin()'s hold lives, so the original build is what is drawn.
        const Geometry_edit& edit = m_geometry_edits[group.geometry_edit.value()];
        group.live_render_shape = render_shape;
        group.vertex_writer.begin(*context.mesh_memory, *edit.geometry.get(), *render_shape.get(), edit.frames, edit.vertices);
    }
}

void Mesh_component_transform::write_frames(Geometry_edit& edit, const erhe::geometry::Frame_carry_state state)
{
    const std::unique_lock<std::shared_mutex> content_lock = edit.geometry->lock_content_for_edit();
    if (state == erhe::geometry::Frame_carry_state::after) {
        edit.frames.update(edit.geometry->get_mesh());
    }
    write_frames_to(edit, edit.geometry->get_attributes(), state);
}

void Mesh_component_transform::write_frames_to(const Geometry_edit& edit, erhe::geometry::Mesh_attributes& attributes, const erhe::geometry::Frame_carry_state state) const
{
    edit.frames.write(attributes, state);
    // Inset, bevel and the extrude along normals show the frames their operation stores: nothing turns there
    // (doc/editor/transform.md "Scalar edits", "Extrude along normals").
    const bool is_of_operation = (m_scalar && m_has_topology_step && m_topology_rebuild) || edit.first_wall_facet.has_value();
    if (is_of_operation && (state == erhe::geometry::Frame_carry_state::after)) {
        const auto keep = [](const erhe::geometry::Frame_carry::Element& element, erhe::geometry::Attribute_present<GEO::vec3f>& normal, erhe::geometry::Attribute_present<GEO::vec4f>& tangent, erhe::geometry::Attribute_present<GEO::vec3f>& bitangent) {
            if (element.before.normal.has_value()) {
                normal.set(element.index, element.before.normal.value());
            }
            if (element.before.tangent.has_value()) {
                tangent.set(element.index, element.before.tangent.value());
            }
            if (element.before.bitangent.has_value()) {
                bitangent.set(element.index, element.before.bitangent.value());
            }
        };
        for (const erhe::geometry::Frame_carry::Element& element : edit.frames.get_corners()) {
            keep(element, attributes.corner_normal, attributes.corner_tangent, attributes.corner_bitangent);
        }
        for (const erhe::geometry::Frame_carry::Vertex_element& element : edit.frames.get_vertices()) {
            keep(element, attributes.vertex_normal, attributes.vertex_tangent, attributes.vertex_bitangent);
        }
        if (edit.first_wall_facet.has_value()) {
            for (const erhe::geometry::Frame_carry::Facet_element& element : edit.frames.get_facets()) {
                if (element.index < edit.first_wall_facet.value()) {
                    keep(element, attributes.facet_normal, attributes.facet_tangent, attributes.facet_bitangent);
                }
            }
        }
    }
    // The free extrude cut the selected faces off the vertices around them: a turned vertex normal
    // would keep the cut-off faces' share, so the vertices take the smooth normal.
    if (m_extrude && edit.is_extruded && !edit.first_wall_facet.has_value() && (state == erhe::geometry::Frame_carry_state::after)) {
        for (const erhe::geometry::Frame_carry::Vertex_element& element : edit.frames.get_vertices()) {
            const std::optional<GEO::vec3f> smooth_normal = attributes.vertex_normal_smooth.try_get(element.index);
            if (attributes.vertex_normal.has(element.index) && smooth_normal.has_value()) {
                attributes.vertex_normal.set(element.index, smooth_normal.value());
            }
        }
    }
}

void Mesh_component_transform::announce_corners(App_context& context, const Geometry_edit& edit)
{
    if (context.mesh_component_selection_tool != nullptr) {
        context.mesh_component_selection_tool->on_corner_frames_edited(*edit.geometry.get(), edit.corners, Welded_groups::kept);
    }
}

void Mesh_component_transform::write_live_state(App_context& context, const erhe::geometry::Frame_carry_state state)
{
    for (Geometry_edit& edit : m_geometry_edits) {
        write_frames(edit, state);
        announce_corners(context, edit);
    }
    for (Group& group : m_groups) {
        if (!group.geometry_edit.has_value()) {
            continue;
        }
        const Geometry_edit& edit = m_geometry_edits[group.geometry_edit.value()];
        if (group.live_render_shape) {
            group.vertex_writer.write(*context.mesh_memory, *edit.geometry.get(), *group.live_render_shape.get());
            update_group_bounds(group, edit);
        }
        notify_group_bounds(group);
    }
}

void Mesh_component_transform::extrude_group(App_context& context, Group& group)
{
    const std::shared_ptr<erhe::scene::Mesh> mesh = group.mesh.lock();
    if (!mesh) {
        return;
    }
    const std::vector<erhe::scene::Mesh_primitive>& current_primitives = mesh->get_primitives();
    if ((group.primitive_index >= current_primitives.size()) || !current_primitives[group.primitive_index].primitive) {
        return;
    }
    const erhe::scene::Mesh_primitive& original_mesh_primitive = current_primitives[group.primitive_index];
    if (!original_mesh_primitive.primitive->render_shape) {
        return;
    }

    // Resolve the live selection entry (sets + mode) on the original geometry.
    Mesh_component_selection* selection = context.mesh_component_selection;
    if (selection == nullptr) {
        return;
    }
    const Mesh_component_entry* entry = selection->find_entry(mesh, group.primitive_index, group.geometry);
    if (entry == nullptr) {
        return;
    }
    const Mesh_component_mode mode = selection->get_mode();

    // Build the extruded copy (topology change). Original vertex/facet indices are
    // preserved; new duplicates/faces are appended. In a normal extrude mode the builder
    // also returns a per-moved-vertex normal (geometry-local) in move_directions.
    const Extrude_normal_mode                    normal_mode = to_extrude_normal_mode(m_transform_mode);
    const bool                                   by_library  = (mode == Mesh_component_mode::face) && (normal_mode == Extrude_normal_mode::group);
    std::shared_ptr<erhe::geometry::Geometry>    extruded_geometry;
    std::vector<GEO::index_t>                    moved_vertices;
    std::set<GEO::index_t>                       selection_vertices;
    std::set<GEO::index_t>                       selection_facets;
    std::set<Mesh_edge_key>                      selection_edges;
    std::vector<GEO::vec3f>                      local_directions; // of the normal modes but the library's
    std::optional<Extrude_walls>                 walls;
    std::optional<Group::Normal_extrude_state>   normal_extrude;
    // Taken now: the selection entry and group.geometry are about to change.
    if (by_library) {
        // The distance is the gizmo travel over the scale of the node.
        const float mean_scale = get_mean_scale(group.world_from_node);
        if (!std::isnormal(mean_scale)) {
            group.refuse(context, "the node has a scale of 0, so no distance in the scene is one in the mesh");
            return;
        }
        Normal_extrude made = extrude_facets_along_normals(*group.geometry, entry->facets);
        if (!made.is_valid()) {
            return;
        }
        extruded_geometry = std::move(made.geometry);
        moved_vertices    = std::move(made.moved_vertices);
        selection_facets  = entry->facets; // facets keep their indices at distance 0
        normal_extrude    = Group::Normal_extrude_state{.source = group.geometry, .facets = entry->facets, .directions = std::move(made.move_directions)};
        normal_extrude->limits[0]  = made.limit;
        normal_extrude->mean_scale = mean_scale;
    } else {
        Extrude_result extrude = extrude_mesh_components(*group.geometry, mode, entry->vertices, entry->edges, entry->facets, normal_mode);
        if (!extrude.is_valid()) {
            return;
        }
        if (mode == Mesh_component_mode::face) {
            walls = Extrude_walls{.source = group.geometry, .facets = entry->facets, .detached = std::move(extrude.detached)};
        }
        extruded_geometry  = std::move(extrude.geometry);
        moved_vertices     = std::move(extrude.moved_vertices);
        selection_vertices = std::move(extrude.selection_vertices);
        selection_facets   = std::move(extrude.selection_facets);
        selection_edges    = std::move(extrude.selection_edges);
        local_directions   = std::move(extrude.move_directions);
    }

    const erhe::primitive::Normal_style normal_style = original_mesh_primitive.primitive->render_shape->get_normal_style();
    const erhe::primitive::Build_info   build_info   = make_geometry_edit_build_info(context, *mesh);
    std::shared_ptr<erhe::primitive::Primitive> extrude_primitive = std::make_shared<erhe::primitive::Primitive>(extruded_geometry);
    extrude_primitive->lod_settings = original_mesh_primitive.primitive->lod_settings; // the edit keeps the LOD request
    if (!build_edit_primitive(*extrude_primitive, build_info, normal_style)) {
        group.refuse(context, c_primitive_build_refusal);
        return;
    }

    // Record before/after Mesh_primitive for the commit's swap operation.
    group.extrude_before          = original_mesh_primitive;
    group.extrude_after.primitive = extrude_primitive;
    group.extrude_after.material  = original_mesh_primitive.material;

    group.replace_primitive(context, group.extrude_after);

    // Redirect the component selection onto the extruded geometry, carrying the
    // post-extrude selection sets (the moved duplicates / re-pointed facets). The
    // original-geometry entry goes dormant; is_live() follows the mesh's current
    // geometry, so the selection survives the extrude and its undo.
    selection->set_after_operation(mesh, group.primitive_index, extruded_geometry, selection_vertices, selection_facets, selection_edges);

    // Redirect the group to move the extruded (duplicate + interior) vertices. They
    // start coincident with their originals; capture that as the move's start state.
    group.geometry = extruded_geometry;
    group.vertices = std::move(moved_vertices);
    const GEO::Mesh& geo_mesh = group.geometry->get_mesh();
    group.before_local.clear();
    group.before_local.reserve(group.vertices.size());
    for (const GEO::index_t vertex : group.vertices) {
        const GEO::vec3f p = get_pointf(geo_mesh.vertices, vertex);
        group.before_local.push_back(glm::vec3{p.x, p.y, p.z});
    }

    // Normal modes: transform the per-vertex normals from geometry-local to world space
    // (direction transform = inverse-transpose of the node basis) so apply() can slide each
    // vertex along its own normal regardless of node rotation/scale. Parallel to
    // group.vertices. Left empty for plain extrude, which uses the gizmo delta.
    group.move_directions.clear();
    const glm::mat3 node_basis = glm::mat3{group.world_from_node};
    if (normal_extrude.has_value()) {
        // The library moves in mesh space: the world direction of each move, for the mean direction of the drag.
        group.move_directions.reserve(group.vertices.size());
        for (const GEO::vec3& local_direction : normal_extrude->directions) {
            const glm::vec3 world_direction = node_basis * glm::vec3{glm::dvec3{local_direction.x, local_direction.y, local_direction.z}};
            const float     length          = glm::length(world_direction);
            group.move_directions.push_back((length > 1e-6f) ? (world_direction / length) : glm::vec3{0.0f});
        }
    } else if ((normal_mode != Extrude_normal_mode::none) && (local_directions.size() == group.vertices.size())) {
        const glm::mat3 normal_matrix = glm::transpose(glm::inverse(node_basis));
        group.move_directions.reserve(group.vertices.size());
        for (const GEO::vec3f& local_direction : local_directions) {
            glm::vec3   world_direction = normal_matrix * glm::vec3{local_direction.x, local_direction.y, local_direction.z};
            const float length          = glm::length(world_direction);
            world_direction = (length > 1e-6f) ? (world_direction / length) : glm::vec3{0.0f, 1.0f, 0.0f};
            group.move_directions.push_back(world_direction);
        }
    }

    group.extrude_walls  = std::move(walls);
    group.normal_extrude = std::move(normal_extrude);
    group.extruded       = true;
}

auto Mesh_component_transform::limit_normal_extrude(const float amount) -> float
{
    const bool        is_below = (amount < 0.0f);
    std::size_t       told     = m_groups.size();
    float             least    = std::numeric_limits<float>::infinity(); // world units
    for (std::size_t i = 0, end = m_groups.size(); i < end; ++i) {
        if (!m_groups[i].normal_extrude.has_value()) {
            continue;
        }
        Group::Normal_extrude_state&         state = m_groups[i].normal_extrude.value();
        std::optional<Component_edit_limit>& limit = state.limits[is_below ? 1 : 0];
        if (!limit.has_value()) {
            limit = get_normal_extrude_limit(*state.source, state.facets, is_below ? -1.0f : 1.0f);
        }
        const float stop = limit->stop * state.mean_scale;
        if ((told == m_groups.size()) || (stop < least)) {
            told  = i;
            least = stop;
        }
    }
    if (told == m_groups.size()) {
        return amount;
    }
    const bool  is_stopped = !(std::abs(amount) < least);
    const float taken      = is_stopped ? std::copysign(least, amount) : amount;
    for (std::size_t i = 0, end = m_groups.size(); i < end; ++i) {
        if (!m_groups[i].normal_extrude.has_value()) {
            continue;
        }
        Group::Normal_extrude_state& state = m_groups[i].normal_extrude.value();
        // At the stop the mesh that sets it has the very distance at which the commit welds.
        state.distance = (is_stopped && (i == told)) ? std::copysign(state.limits[is_below ? 1 : 0]->stop, amount) : (taken / state.mean_scale);
    }

    const bool is_told = m_has_edit_state && (m_edit_state_group == told) && (m_edit_state_below == is_below);
    m_has_edit_state        = true;
    m_edit_state_group      = told;
    m_edit_state_below      = is_below;
    m_edit_state.kind       = "extrude_group_normal";
    m_edit_state.label      = "Extrude (Group Normal)";
    m_edit_state.value      = m_groups[told].normal_extrude->distance;
    m_edit_state.is_stopped = is_stopped;
    if (!is_told) {
        const std::shared_ptr<erhe::scene::Mesh> mesh = m_groups[told].mesh.lock();
        m_edit_state.limit     = m_groups[told].normal_extrude->limits[is_below ? 1 : 0].value();
        m_edit_state.mesh_name = mesh ? mesh->get_name() : std::string{};
        describe(m_edit_state, (m_groups.size() > 1) ? (" of " + m_edit_state.mesh_name) : std::string{});
    }
    m_edit_state.depth = 0.0f;
    describe_status(m_edit_state);
    return taken;
}

void Mesh_component_transform::limit_scalar(Scalar_input& input)
{
    bool is_told = m_has_edit_state;
    if (m_scalar_limit_at_depth && (input.depth != m_scalar_limit_depth)) {
        m_scalar_limit       = m_scalar_limit_at_depth(input.depth);
        m_scalar_limit_depth = input.depth;
        is_told              = false;
    }
    if (m_scalar_is_stop_asked && (input.depth != m_scalar_stop_depth)) {
        is_told                = is_told && (m_scalar_limit.stop == m_scalar_limit.limit);
        m_scalar_limit.stop    = m_scalar_limit.limit;
        m_scalar_is_stop_asked = false;
    }
    // Within the last share of the limit the library says where the commit ends: at it, or just short of it.
    const bool is_near = std::isfinite(m_scalar_limit.limit) && !(input.factor < (m_scalar_limit.limit * erhe::geometry::operation::c_limit_stop));
    if (is_near && !m_scalar_is_stop_asked && m_scalar_stop_at_limit) {
        const float stop = m_scalar_stop_at_limit(m_scalar_limit.limit, input.depth);
        is_told                = is_told && (stop == m_scalar_limit.stop);
        m_scalar_limit.stop    = stop;
        m_scalar_is_stop_asked = true;
        m_scalar_stop_depth    = input.depth;
    }
    const bool is_stopped = !(input.factor < m_scalar_limit.stop);
    if (is_stopped) {
        input.factor = m_scalar_limit.stop;
    }
    m_has_edit_state        = true;
    m_edit_state_group      = 0;
    m_edit_state_below      = false;
    m_edit_state.kind       = c_str(m_scalar_kind);
    m_edit_state.label      = (m_scalar_kind == Scalar_edit_kind::inset) ? "Inset" : "Bevel";
    m_edit_state.value      = input.factor;
    m_edit_state.depth      = input.depth;
    m_edit_state.is_stopped = is_stopped;
    if (!is_told) {
        const std::shared_ptr<erhe::scene::Mesh> mesh = m_groups.empty() ? std::shared_ptr<erhe::scene::Mesh>{} : m_groups.front().mesh.lock();
        m_edit_state.limit     = m_scalar_limit;
        m_edit_state.mesh_name = mesh ? mesh->get_name() : std::string{};
        describe(m_edit_state, std::string{});
    }
    describe_status(m_edit_state);
}

void describe_status(Component_edit_state& state)
{
    state.status_text.clear();
    if (state.is_stopped) {
        // As the limit is told, so that the value is not above it in the text.
        fmt::format_to(std::back_inserter(state.status_text), "{} {}{}", state.label, (state.value < 0.0f) ? "-" : "", describe_room(std::abs(state.value)));
    } else {
        fmt::format_to(std::back_inserter(state.status_text), "{} {:.4g}", state.label, state.value);
    }
    if (state.depth != 0.0f) {
        fmt::format_to(std::back_inserter(state.status_text), ", depth {:.4g}", state.depth);
    }
    if (!state.limit_text.empty()) {
        fmt::format_to(std::back_inserter(state.status_text), ", {}", state.limit_text);
    }
    if (!state.turned_walls_text.empty()) {
        fmt::format_to(std::back_inserter(state.status_text), ". {}", state.turned_walls_text);
    }
}

void describe(Component_edit_state& state, const std::string& of_what)
{
    state.limit_text.clear();
    state.turned_walls_text.clear();
    if (std::isfinite(state.limit.stop)) {
        const Amount_limit limit{
            .name        = "",
            .asked       = state.value,
            .limit       = state.limit.stop,
            .cause       = state.limit.cause,
            .edge_length = state.limit.edge_length,
            .facet       = state.limit.facet
        };
        state.limit_text = fmt::format("limit {}: {}", describe_room(limit), describe_limit_place(limit, of_what));
    }
    if (state.limit.turned_walls > 0) {
        state.turned_walls_text = describe_turned_walls(state.limit.turned_walls);
    }
}

auto Mesh_component_transform::commit_normal_extrude_group(const Group& group, const erhe::primitive::Normal_style normal_style, std::set<GEO::index_t>& out_selected_facets) const -> std::shared_ptr<erhe::geometry::Geometry>
{
    const Group::Normal_extrude_state& state = group.normal_extrude.value();
    Normal_extrude_commit              made  = commit_normal_extrude(*state.source, state.facets, state.distance, normal_style);
    out_selected_facets = std::move(made.selected_facets);
    if (made.is_welded || !group.geometry_edit.has_value()) {
        // Vertices have other indices than in the drag. A mesh without smooth normals gets none: they would be shown.
        const erhe::geometry::Attribute_present<GEO::vec3f>& source_smooth = state.source->get_attributes().vertex_normal_smooth;
        bool                                                 has_smooth    = false;
        for (GEO::index_t vertex = 0, end = state.source->get_mesh().vertices.nb(); (vertex < end) && !has_smooth; ++vertex) {
            has_smooth = source_smooth.has(vertex);
        }
        if (has_smooth) {
            made.geometry->process({.flags = erhe::geometry::Geometry::process_flag_compute_smooth_vertex_normals});
        }
        return made.geometry;
    }
    // The topology of the drag: the smooth normals it showed, and on each wall its normal, which is the operation's but for the last bit.
    const Geometry_edit&                      edit         = m_geometry_edits[group.geometry_edit.value()];
    const std::unique_lock<std::shared_mutex> content_lock = made.geometry->lock_content_for_edit();
    erhe::geometry::Mesh_attributes&          attributes   = made.geometry->get_attributes();
    const GEO::Mesh&                          mesh         = made.geometry->get_mesh();
    for (const erhe::geometry::Frame_carry::Vertex_element& element : edit.frames.get_vertices()) {
        if (element.smooth_after.has_value()) {
            attributes.vertex_normal_smooth.set(element.index, element.smooth_after.value());
        } else {
            attributes.vertex_normal_smooth.unset(element.index);
        }
    }
    for (const erhe::geometry::Frame_carry::Facet_element& element : edit.frames.get_facets()) {
        const GEO::vec3f shown = element.after.normal.value_or(GEO::vec3f{0.0f, 0.0f, 0.0f});
        if ((element.index < edit.first_wall_facet.value()) || (GEO::length2(shown) < 1e-20f)) {
            continue;
        }
        attributes.facet_normal.set(element.index, shown); // what the point at its centre is drawn with
        if (!attributes.corner_normal.has(mesh.facets.corners_begin(element.index))) {
            continue;
        }
        for (const GEO::index_t corner : mesh.facets.corners(element.index)) {
            attributes.corner_normal.set(corner, shown);
        }
    }
    return made.geometry;
}

auto c_str(const Scalar_edit_kind kind) -> const char*
{
    switch (kind) {
        case Scalar_edit_kind::edge_slide:   return "edge_slide";
        case Scalar_edit_kind::vertex_slide: return "vertex_slide";
        case Scalar_edit_kind::inset:        return "inset";
        case Scalar_edit_kind::bevel:        return "bevel";
        default:                             return "?";
    }
}

namespace {

[[nodiscard]] auto transform_point(const glm::mat4& m, const glm::vec3& p) -> glm::vec3
{
    return glm::vec3{m * glm::vec4{p, 1.0f}};
}

// The far vertex of `facet`'s other edge at `vertex`, given the near vertex
// `from` of one of the facet's two edges at `vertex`; GEO::NO_INDEX when
// `from` is not next to `vertex` in the facet.
[[nodiscard]] auto facet_other_neighbour(const GEO::Mesh& mesh, const GEO::index_t facet, const GEO::index_t vertex, const GEO::index_t from) -> GEO::index_t
{
    const GEO::index_t corner_begin = mesh.facets.corners_begin(facet);
    const GEO::index_t corner_count = mesh.facets.corners_end(facet) - corner_begin;
    for (GEO::index_t local = 0; local < corner_count; ++local) {
        if (mesh.facet_corners.vertex(corner_begin + local) != vertex) {
            continue;
        }
        const GEO::index_t next = mesh.facet_corners.vertex(corner_begin + ((local + 1) % corner_count));
        const GEO::index_t prev = mesh.facet_corners.vertex(corner_begin + ((local + corner_count - 1) % corner_count));
        if (next == from) {
            return prev;
        }
        if (prev == from) {
            return next;
        }
    }
    return GEO::NO_INDEX;
}

// The facet across the manifold edge (v0, v1) from `facet`; GEO::NO_INDEX for
// a boundary edge.
[[nodiscard]] auto facet_across(const erhe::geometry::Geometry& geometry, const GEO::index_t v0, const GEO::index_t v1, const GEO::index_t facet) -> GEO::index_t
{
    const GEO::index_t edge = geometry.get_edge(v0, v1);
    if (edge == GEO::NO_EDGE) {
        return GEO::NO_INDEX;
    }
    const std::span<const GEO::index_t> facets = geometry.get_edge_facets(edge);
    if (facets.size() != 2) {
        return GEO::NO_INDEX;
    }
    if (facets[0] == facet) {
        return facets[1];
    }
    if (facets[1] == facet) {
        return facets[0];
    }
    return GEO::NO_INDEX;
}

// Edge slide side consistency (doc/plans/mesh_modeling.md section 4.6): which
// side of the previous loop edge `facet` belongs to. `facet` holds the loop
// edge (vertex, from); the walk goes around `vertex` through the fan of facets
// away from that edge (never crossing the previous loop edge, whose facets are
// previous_facets) until it reaches a facet already assigned to a side. The
// first step covers "same facet", the second "same rail target". -1 when the
// fan ends at a boundary first.
[[nodiscard]] auto resolve_fan_side(
    const erhe::geometry::Geometry& geometry,
    const GEO::Mesh&                mesh,
    const GEO::index_t              facet,
    const GEO::index_t              vertex,
    const GEO::index_t              from,
    const GEO::index_t              previous_vertex,
    const GEO::index_t* const       previous_facets
) -> int
{
    GEO::index_t current = facet;
    GEO::index_t near_vertex = from;
    for (int guard = 0; guard < 256; ++guard) {
        if (current == previous_facets[0]) {
            return 0;
        }
        if (current == previous_facets[1]) {
            return 1;
        }
        const GEO::index_t far_vertex = facet_other_neighbour(mesh, current, vertex, near_vertex);
        if ((far_vertex == GEO::NO_INDEX) || (far_vertex == previous_vertex)) {
            return -1;
        }
        const GEO::index_t next = facet_across(geometry, vertex, far_vertex, current);
        if ((next == GEO::NO_INDEX) || (next == facet)) {
            return -1;
        }
        current = next;
        near_vertex = far_vertex;
    }
    return -1;
}

[[nodiscard]] auto facet_newell_normal(const GEO::Mesh& mesh, const GEO::index_t facet) -> glm::vec3
{
    glm::vec3          normal{0.0f};
    const GEO::index_t corner_begin = mesh.facets.corners_begin(facet);
    const GEO::index_t corner_count = mesh.facets.corners_end(facet) - corner_begin;
    for (GEO::index_t local = 0; local < corner_count; ++local) {
        const glm::vec3 a = position_of(mesh, mesh.facet_corners.vertex(corner_begin + local));
        const glm::vec3 b = position_of(mesh, mesh.facet_corners.vertex(corner_begin + ((local + 1) % corner_count)));
        normal += glm::cross(a, b);
    }
    return normal;
}

// Section 4.6: an interior loop vertex of valence 2 has no rail. It slides
// across its facet on that side: to the opposite corner of a quad, or along
// the facet's in-plane direction perpendicular to the loop to where that ray
// leaves the facet (n-gon; the facet centroid when no edge is hit).
[[nodiscard]] auto valence_two_destination(
    const GEO::Mesh&   mesh,
    const GEO::index_t facet,
    const GEO::index_t vertex,
    const GEO::index_t previous_vertex,
    const GEO::index_t next_vertex
) -> glm::vec3
{
    const GEO::index_t corner_begin = mesh.facets.corners_begin(facet);
    const GEO::index_t corner_count = mesh.facets.corners_end(facet) - corner_begin;
    const glm::vec3    p            = position_of(mesh, vertex);
    glm::vec3          centroid{0.0f};
    GEO::index_t       vertex_local = 0;
    for (GEO::index_t local = 0; local < corner_count; ++local) {
        const GEO::index_t corner_vertex = mesh.facet_corners.vertex(corner_begin + local);
        centroid += position_of(mesh, corner_vertex);
        if (corner_vertex == vertex) {
            vertex_local = local;
        }
    }
    centroid /= static_cast<float>(corner_count);
    if (corner_count == 4) {
        return position_of(mesh, mesh.facet_corners.vertex(corner_begin + ((vertex_local + 2) % 4)));
    }

    const glm::vec3 normal  = facet_newell_normal(mesh, facet);
    const glm::vec3 tangent = position_of(mesh, next_vertex) - position_of(mesh, previous_vertex);
    glm::vec3       direction = glm::cross(normal, tangent);
    if (glm::dot(direction, direction) < 1e-20f) {
        return centroid;
    }
    if (glm::dot(centroid - p, direction) < 0.0f) {
        direction = -direction;
    }
    direction = glm::normalize(direction);
    float best = std::numeric_limits<float>::max();
    for (GEO::index_t local = 0; local < corner_count; ++local) {
        const GEO::index_t va = mesh.facet_corners.vertex(corner_begin + local);
        const GEO::index_t vb = mesh.facet_corners.vertex(corner_begin + ((local + 1) % corner_count));
        if ((va == vertex) || (vb == vertex)) {
            continue;
        }
        const glm::vec3 a     = position_of(mesh, va);
        const glm::vec3 e     = position_of(mesh, vb) - a;
        const float     denom = glm::dot(glm::cross(direction, e), normal);
        if (std::abs(denom) < 1e-20f) {
            continue;
        }
        const float s = glm::dot(glm::cross(a - p, e), normal) / denom;
        const float r = glm::dot(glm::cross(a - p, direction), normal) / denom;
        if ((s > 1e-6f) && (r >= -1e-4f) && (r <= 1.0f + 1e-4f) && (s < best)) {
            best = s;
        }
    }
    return (best < std::numeric_limits<float>::max()) ? (p + (best * direction)) : centroid;
}

// Section 4.6: where the loop turns (the two loop edges' facets on one side
// give different rails), the destination is the corner of the slid loop: the
// intersection of the line through the previous rail's end parallel to the
// previous loop edge and the line through the next rail's end parallel to the
// next loop edge, when it lies inside the cone the two rails span; otherwise
// the midpoint of the two rail ends.
[[nodiscard]] auto turn_destination(
    const glm::vec3& p,
    const glm::vec3& previous_p,
    const glm::vec3& next_p,
    const glm::vec3& previous_rail_end,
    const glm::vec3& next_rail_end
) -> glm::vec3
{
    const glm::vec3 midpoint = 0.5f * (previous_rail_end + next_rail_end);
    const glm::vec3 d1 = p - previous_p;
    const glm::vec3 d2 = next_p - p;
    const glm::vec3 r  = previous_rail_end - next_rail_end;
    const float     a  = glm::dot(d1, d1);
    const float     b  = glm::dot(d1, d2);
    const float     e  = glm::dot(d2, d2);
    const float     c  = glm::dot(d1, r);
    const float     f  = glm::dot(d2, r);
    const float     denominator = (a * e) - (b * b);
    if (denominator <= (1e-8f * a * e)) {
        return midpoint; // parallel loop edges
    }
    const float     s = ((b * f) - (c * e)) / denominator;
    const float     t = ((a * f) - (b * c)) / denominator;
    const glm::vec3 x = 0.5f * ((previous_rail_end + (s * d1)) + (next_rail_end + (t * d2)));

    // x - p = alpha * rail_a + beta * rail_b with alpha, beta >= 0.
    const glm::vec3 rail_a = previous_rail_end - p;
    const glm::vec3 rail_b = next_rail_end - p;
    const glm::vec3 q      = x - p;
    const float     aa     = glm::dot(rail_a, rail_a);
    const float     ab     = glm::dot(rail_a, rail_b);
    const float     bb     = glm::dot(rail_b, rail_b);
    const float     det    = (aa * bb) - (ab * ab);
    if (std::abs(det) <= (1e-8f * aa * bb)) {
        return midpoint;
    }
    const float qa    = glm::dot(q, rail_a);
    const float qb    = glm::dot(q, rail_b);
    const float alpha = ((qa * bb) - (qb * ab)) / det;
    const float beta  = ((qb * aa) - (qa * ab)) / det;
    return ((alpha >= -1e-4f) && (beta >= -1e-4f)) ? x : midpoint;
}

// Mean value coordinates (Floater) of x in a planar polygon; false when the
// polygon is degenerate. A point on a corner or an edge gets the exact corner
// or linear edge weights.
[[nodiscard]] auto mean_value_weights(const std::vector<glm::vec2>& polygon, const glm::vec2 x, std::vector<float>& weights) -> bool
{
    const std::size_t n = polygon.size();
    weights.assign(n, 0.0f);
    if (n < 3) {
        return false;
    }
    for (std::size_t j = 0; j < n; ++j) {
        const glm::vec2 s = polygon[j] - x;
        if (glm::dot(s, s) < 1e-14f) {
            weights[j] = 1.0f;
            return true;
        }
    }
    const auto cross2 = [](const glm::vec2 a, const glm::vec2 b) -> float { return (a.x * b.y) - (a.y * b.x); };
    for (std::size_t j = 0; j < n; ++j) {
        const std::size_t k  = (j + 1) % n;
        const glm::vec2   sj = polygon[j] - x;
        const glm::vec2   sk = polygon[k] - x;
        const float       rj = glm::length(sj);
        const float       rk = glm::length(sk);
        if ((std::abs(cross2(sj, sk)) <= (1e-6f * rj * rk)) && (glm::dot(sj, sk) < 0.0f)) {
            weights[j] = rk / (rj + rk);
            weights[k] = rj / (rj + rk);
            return true;
        }
    }
    // tan(alpha_j / 2) of the angle at x spanned by corners j and j + 1.
    const auto half_angle_tangent = [&](const std::size_t j) -> float {
        const std::size_t k     = (j + 1) % n;
        const glm::vec2   sj    = polygon[j] - x;
        const glm::vec2   sk    = polygon[k] - x;
        const float       cross = cross2(sj, sk);
        const float       rr    = glm::length(sj) * glm::length(sk);
        if (std::abs(cross) <= (1e-9f * rr)) {
            return 0.0f;
        }
        return (rr - glm::dot(sj, sk)) / cross;
    };
    float sum = 0.0f;
    for (std::size_t j = 0; j < n; ++j) {
        const float t_before = half_angle_tangent((j + n - 1) % n);
        const float t_after  = half_angle_tangent(j);
        weights[j] = (t_before + t_after) / glm::length(polygon[j] - x);
        sum += weights[j];
    }
    if (std::abs(sum) < 1e-12f) {
        return false;
    }
    for (float& weight : weights) {
        weight /= sum;
    }
    return true;
}

[[nodiscard]] auto project_point(const Viewport_scene_view& view, const glm::vec3& position_in_world) -> std::optional<glm::vec2>
{
    const std::optional<glm::vec3> projected = view.project_to_viewport(position_in_world);
    if (!projected.has_value()) {
        return std::nullopt;
    }
    return glm::vec2{projected.value()};
}

constexpr float c_rail_epsilon = 1e-12f;

} // anonymous namespace

void Mesh_component_transform::update_group_bounds(const Group& group, const Geometry_edit& edit)
{
    // The primitive's bounds follow the written positions: Primitive::
    // get_bounding_box() is what Mesh::get_aabb_world(), the shadow fit,
    // framing and the draw-list entry AABB derive from, and the commit swaps
    // in a rebuilt primitive with exact bounds. The box only grows during
    // the drag; the bounding sphere stays as built until the rebuild.
    erhe::primitive::Buffer_mesh& buffer_mesh = group.live_render_shape->get_mutable_renderable_mesh();
    for (const GEO::index_t vertex : edit.vertices) {
        const glm::vec3 position = position_of(edit.geometry->get_mesh(), vertex);
        buffer_mesh.bounding_box.include(position);
        // A skinned mesh is bounded per joint (the posed bounds of the shadow
        // map cache and Mesh::get_aabb_world()): the joints the vertex follows
        // grow with it, until the commit's rebuild computes them exactly.
        if (!buffer_mesh.joint_bounding_boxes.empty()) {
            erhe::primitive::include_vertex_in_joint_bounding_boxes(buffer_mesh, edit.geometry->get_attributes(), vertex, position);
        }
    }
}

void Mesh_component_transform::notify_group_bounds(const Group& group)
{
    const std::shared_ptr<erhe::scene::Mesh> mesh = group.mesh.lock();
    if (mesh) {
        mesh->notify_primitive_bounds_changed();
    }
}

void Mesh_component_transform::fork_shared_groups(App_context& context)
{
    for (Group& group : m_groups) {
        if (group.before_local.size() == group.vertices.size()) {
            group.fork_if_shared(context);
        }
    }
}

auto Mesh_component_transform::build_scalar(
    App_context&                      context,
    const Scalar_edit_kind            kind,
    const Scalar_topology_step* const topology_step
) -> bool
{
    m_slide_vertices.clear();
    m_slide_neighbours.clear();
    m_slide_loop_swapped.clear();
    m_inset_directions.clear();
    m_inset_depth_directions.clear();
    m_slide_active            = 0;
    m_slide_last_side         = 0;
    m_slide_neighbours_picked = false;
    for (std::size_t group_index = 0, end = m_groups.size(); group_index < end; ++group_index) {
        bool ok = false;
        switch (kind) {
            case Scalar_edit_kind::edge_slide:   ok = build_edge_slide  (context, group_index); break;
            case Scalar_edit_kind::vertex_slide: ok = build_vertex_slide(context, group_index); break;
            case Scalar_edit_kind::inset:
            case Scalar_edit_kind::bevel:        ok = (topology_step != nullptr) && build_inset(group_index, *topology_step); break;
            default: break;
        }
        if (!ok) {
            m_slide_vertices.clear();
            m_slide_neighbours.clear();
            m_slide_loop_swapped.clear();
            m_inset_directions.clear();
            m_inset_depth_directions.clear();
            return false;
        }
    }
    if (m_slide_vertices.empty()) {
        log_trs_tool->info("{}: nothing to slide", c_str(kind));
        return false;
    }
    if (kind == Scalar_edit_kind::edge_slide) {
        align_slide_loops_world();
    }
    return true;
}

auto Mesh_component_transform::build_edge_slide(App_context& context, const std::size_t group_index) -> bool
{
    Group&                                   group     = m_groups[group_index];
    const std::shared_ptr<erhe::scene::Mesh> mesh      = group.mesh.lock();
    Mesh_component_selection*                selection = context.mesh_component_selection;
    if (!mesh || (selection == nullptr) || !group.geometry) {
        return false;
    }
    const Mesh_component_entry* entry = selection->find_entry(mesh, group.primitive_index, group.geometry);
    if (entry == nullptr) {
        return false;
    }
    const erhe::geometry::Geometry& geometry = *group.geometry;
    if (!geometry.has_connectivity() || !geometry.has_edge_connectivity()) {
        log_trs_tool->info("Edge slide: '{}' has no edge connectivity", mesh->get_name());
        return false;
    }
    const GEO::Mesh& geo_mesh        = geometry.get_mesh();
    const glm::mat4  world_from_node = mesh->world_from_node();

    // Every selected edge must be manifold or boundary.
    m_slide_edge_pairs.clear();
    for (const Mesh_edge_key& key : entry->edges) {
        const GEO::index_t edge = geometry.get_edge(key.first, key.second);
        if (edge == GEO::NO_EDGE) {
            return false;
        }
        const std::size_t facet_count = geometry.get_edge_facets(edge).size();
        if ((facet_count < 1) || (facet_count > 2)) {
            log_trs_tool->info("Edge slide refused: edge {}-{} of '{}' has {} facets", key.first, key.second, mesh->get_name(), facet_count);
            return false;
        }
        m_slide_edge_pairs.emplace_back(key.first, key.second);
        m_slide_edge_pairs.emplace_back(key.second, key.first);
    }
    group.vertices.clear();
    group.slide_offset = m_slide_vertices.size();
    if (m_slide_edge_pairs.empty()) {
        return true; // this mesh has no selected edges; it takes no part in the slide
    }
    std::sort(m_slide_edge_pairs.begin(), m_slide_edge_pairs.end());

    // Every selected vertex must be on one or two selected edges.
    m_slide_unique_vertices.clear();
    for (const std::pair<GEO::index_t, GEO::index_t>& pair : m_slide_edge_pairs) {
        if (m_slide_unique_vertices.empty() || (m_slide_unique_vertices.back() != pair.first)) {
            m_slide_unique_vertices.push_back(pair.first);
        }
    }
    const auto selected_neighbours = [this](const GEO::index_t vertex, GEO::index_t out[2]) -> std::size_t {
        using Pair = std::pair<GEO::index_t, GEO::index_t>;
        const auto first = std::lower_bound(m_slide_edge_pairs.begin(), m_slide_edge_pairs.end(), Pair{vertex, 0});
        const auto last  = std::upper_bound(first, m_slide_edge_pairs.end(), Pair{vertex, std::numeric_limits<GEO::index_t>::max()});
        std::size_t count = 0;
        for (auto i = first; i != last; ++i) {
            if (count < 2) {
                out[count] = i->second;
            }
            ++count;
        }
        return count;
    };
    for (const GEO::index_t vertex : m_slide_unique_vertices) {
        GEO::index_t neighbours[2];
        const std::size_t count = selected_neighbours(vertex, neighbours);
        if (count > 2) {
            log_trs_tool->info("Edge slide refused: vertex {} of '{}' is on {} selected edges", vertex, mesh->get_name(), count);
            return false;
        }
    }
    const auto slot_of = [this](const GEO::index_t vertex) -> std::size_t {
        return static_cast<std::size_t>(
            std::lower_bound(m_slide_unique_vertices.begin(), m_slide_unique_vertices.end(), vertex) - m_slide_unique_vertices.begin()
        );
    };
    m_slide_visited.assign(m_slide_unique_vertices.size(), 0);

    // Chain the vertices into loops: open loops walk from an end (pass 0),
    // closed loops from anywhere (pass 1, every remaining vertex has two
    // selected edges).
    for (int pass = 0; pass < 2; ++pass) {
        for (std::size_t slot = 0, slot_end = m_slide_unique_vertices.size(); slot < slot_end; ++slot) {
            if (m_slide_visited[slot] != 0) {
                continue;
            }
            const GEO::index_t start = m_slide_unique_vertices[slot];
            GEO::index_t       start_neighbours[2];
            if ((pass == 0) && (selected_neighbours(start, start_neighbours) != 1)) {
                continue;
            }
            m_slide_loop_vertices.clear();
            GEO::index_t previous = GEO::NO_INDEX;
            GEO::index_t current  = start;
            for (;;) {
                m_slide_visited[slot_of(current)] = 1;
                m_slide_loop_vertices.push_back(current);
                GEO::index_t      neighbours[2];
                const std::size_t count = selected_neighbours(current, neighbours);
                GEO::index_t      next  = GEO::NO_INDEX;
                for (std::size_t k = 0; k < count; ++k) {
                    if ((neighbours[k] != previous) && (m_slide_visited[slot_of(neighbours[k])] == 0)) {
                        next = neighbours[k];
                        break;
                    }
                }
                if (next == GEO::NO_INDEX) {
                    break;
                }
                previous = current;
                current  = next;
            }
            const bool        closed     = (pass == 1);
            const std::size_t n          = m_slide_loop_vertices.size();
            if (n < 2) {
                return false;
            }
            const std::size_t edge_count = closed ? n : (n - 1);
            const std::size_t loop_index = m_slide_loop_swapped.size();
            m_slide_loop_swapped.push_back(0);

            // The side facets of each loop edge, consistent along the loop.
            m_slide_loop_facets.assign(2 * edge_count, GEO::NO_INDEX);
            for (std::size_t k = 0; k < edge_count; ++k) {
                const GEO::index_t                  a      = m_slide_loop_vertices[k];
                const GEO::index_t                  b      = m_slide_loop_vertices[(k + 1) % n];
                const std::span<const GEO::index_t> facets = geometry.get_edge_facets(geometry.get_edge(a, b));
                GEO::index_t* const                 sides  = &m_slide_loop_facets[2 * k];
                if (k == 0) {
                    sides[0] = facets[0];
                    sides[1] = (facets.size() > 1) ? facets[1] : GEO::NO_INDEX;
                    continue;
                }
                const GEO::index_t* const previous_sides  = &m_slide_loop_facets[2 * (k - 1)];
                const GEO::index_t        previous_vertex = m_slide_loop_vertices[k - 1];
                int resolved[2]{-1, -1};
                for (std::size_t j = 0; j < facets.size(); ++j) {
                    const int side = resolve_fan_side(geometry, geo_mesh, facets[j], a, b, previous_vertex, previous_sides);
                    if ((side >= 0) && (sides[side] == GEO::NO_INDEX)) {
                        sides[side] = facets[j];
                        resolved[j] = side;
                    }
                }
                for (std::size_t j = 0; j < facets.size(); ++j) {
                    if (resolved[j] >= 0) {
                        continue;
                    }
                    // The empty side: the one the previous edge had no facet on,
                    // else whichever is still free.
                    int free_side = -1;
                    for (int s = 0; s < 2; ++s) {
                        if ((sides[s] == GEO::NO_INDEX) && (previous_sides[s] == GEO::NO_INDEX)) {
                            free_side = s;
                        }
                    }
                    if (free_side < 0) {
                        for (int s = 0; s < 2; ++s) {
                            if (sides[s] == GEO::NO_INDEX) {
                                free_side = s;
                                break;
                            }
                        }
                    }
                    if (free_side >= 0) {
                        sides[free_side] = facets[j];
                    }
                }
            }

            // Each vertex's rail end on each side.
            for (std::size_t i = 0; i < n; ++i) {
                const GEO::index_t vertex          = m_slide_loop_vertices[i];
                const glm::vec3    p               = position_of(geo_mesh, vertex);
                const bool         has_previous    = closed || (i > 0);
                const bool         has_next        = closed || ((i + 1) < n);
                const GEO::index_t previous_vertex = has_previous ? m_slide_loop_vertices[(i + n - 1) % n] : GEO::NO_INDEX;
                const GEO::index_t next_vertex     = has_next     ? m_slide_loop_vertices[(i + 1) % n]     : GEO::NO_INDEX;
                const std::size_t  previous_edge   = (i + edge_count - 1) % edge_count;
                const std::size_t  next_edge       = i;

                Slide_vertex slide_vertex{};
                slide_vertex.group       = group_index;
                slide_vertex.vertex      = vertex;
                slide_vertex.start_world = transform_point(world_from_node, p);
                slide_vertex.loop        = loop_index;
                for (int s = 0; s < 2; ++s) {
                    const GEO::index_t facet_previous = has_previous ? m_slide_loop_facets[(2 * previous_edge) + s] : GEO::NO_INDEX;
                    const GEO::index_t facet_next     = has_next     ? m_slide_loop_facets[(2 * next_edge)     + s] : GEO::NO_INDEX;
                    const GEO::index_t rail_previous  = (facet_previous != GEO::NO_INDEX) ? facet_other_neighbour(geo_mesh, facet_previous, vertex, previous_vertex) : GEO::NO_INDEX;
                    const GEO::index_t rail_next      = (facet_next     != GEO::NO_INDEX) ? facet_other_neighbour(geo_mesh, facet_next,     vertex, next_vertex)     : GEO::NO_INDEX;
                    std::optional<glm::vec3> target{};
                    if ((rail_previous == GEO::NO_INDEX) && (rail_next == GEO::NO_INDEX)) {
                        // A boundary side: zero rail.
                    } else if (rail_previous == GEO::NO_INDEX) {
                        target = position_of(geo_mesh, rail_next);
                    } else if ((rail_next == GEO::NO_INDEX) || (rail_previous == rail_next)) {
                        target = position_of(geo_mesh, rail_previous);
                    } else if ((facet_previous == facet_next) && (geometry.get_vertex_edges(vertex).size() == 2)) {
                        target = valence_two_destination(geo_mesh, facet_previous, vertex, previous_vertex, next_vertex);
                    } else {
                        target = turn_destination(
                            p,
                            position_of(geo_mesh, previous_vertex),
                            position_of(geo_mesh, next_vertex),
                            position_of(geo_mesh, rail_previous),
                            position_of(geo_mesh, rail_next)
                        );
                    }
                    if (target.has_value()) {
                        slide_vertex.side[s] = transform_point(world_from_node, target.value()) - slide_vertex.start_world;
                    }
                }
                m_slide_vertices.push_back(slide_vertex);
                group.vertices.push_back(vertex);
            }
        }
    }
    return true;
}

auto Mesh_component_transform::build_inset(const std::size_t group_index, const Scalar_topology_step& topology_step) -> bool
{
    Group&                                   group = m_groups[group_index];
    const std::shared_ptr<erhe::scene::Mesh> mesh  = group.mesh.lock();
    if (!mesh || !group.geometry) {
        return false;
    }
    const std::size_t count = topology_step.inset_vertices.size();
    if ((topology_step.inset_directions.size() != count) || (topology_step.inset_depth_directions.size() != count)) {
        return false;
    }
    const GEO::Mesh& geo_mesh        = group.geometry->get_mesh();
    const glm::mat4  world_from_node = mesh->world_from_node();
    const glm::mat3  world_from_node_3x3{world_from_node};
    group.vertices.clear();
    group.slide_offset = m_slide_vertices.size();
    for (std::size_t i = 0; i < count; ++i) {
        const GEO::index_t vertex = topology_step.inset_vertices[i];
        if (vertex >= geo_mesh.vertices.nb()) {
            log_trs_tool->warn("{} refused: vertex {} is not a vertex of '{}'", c_str(m_scalar_kind), vertex, mesh->get_name());
            return false;
        }
        Slide_vertex slide_vertex{};
        slide_vertex.group       = group_index;
        slide_vertex.vertex      = vertex;
        slide_vertex.start_world = transform_point(world_from_node, position_of(geo_mesh, vertex));
        slide_vertex.side[0]     = world_from_node_3x3 * topology_step.inset_directions[i];
        slide_vertex.side[1]     = world_from_node_3x3 * topology_step.inset_depth_directions[i];
        m_slide_vertices.push_back(slide_vertex);
        m_inset_directions.push_back(topology_step.inset_directions[i]);
        m_inset_depth_directions.push_back(topology_step.inset_depth_directions[i]);
        group.vertices.push_back(vertex);
    }
    return true;
}

auto Mesh_component_transform::build_vertex_slide(App_context& context, const std::size_t group_index) -> bool
{
    Group&                                   group     = m_groups[group_index];
    const std::shared_ptr<erhe::scene::Mesh> mesh      = group.mesh.lock();
    Mesh_component_selection*                selection = context.mesh_component_selection;
    if (!mesh || (selection == nullptr) || !group.geometry) {
        return false;
    }
    const Mesh_component_entry* entry = selection->find_entry(mesh, group.primitive_index, group.geometry);
    if (entry == nullptr) {
        return false;
    }
    const erhe::geometry::Geometry& geometry = *group.geometry;
    if (!geometry.has_edge_connectivity()) {
        log_trs_tool->info("Vertex slide: '{}' has no edge connectivity", mesh->get_name());
        return false;
    }
    const GEO::Mesh& geo_mesh        = geometry.get_mesh();
    const glm::mat4  world_from_node = mesh->world_from_node();

    group.vertices.clear();
    group.slide_offset = m_slide_vertices.size();
    for (const GEO::index_t vertex : entry->vertices) {
        Slide_vertex slide_vertex{};
        slide_vertex.group           = group_index;
        slide_vertex.vertex          = vertex;
        slide_vertex.start_world     = transform_point(world_from_node, position_of(geo_mesh, vertex));
        slide_vertex.neighbour_begin = m_slide_neighbours.size();
        for (const GEO::index_t edge : geometry.get_vertex_edges(vertex)) {
            const GEO::index_t v0    = geo_mesh.edges.vertex(edge, 0);
            const GEO::index_t v1    = geo_mesh.edges.vertex(edge, 1);
            const GEO::index_t other = (v0 == vertex) ? v1 : v0;
            m_slide_neighbours.push_back(transform_point(world_from_node, position_of(geo_mesh, other)) - slide_vertex.start_world);
        }
        slide_vertex.neighbour_count = m_slide_neighbours.size() - slide_vertex.neighbour_begin;
        if (slide_vertex.neighbour_count == 0) {
            log_trs_tool->info("Vertex slide refused: vertex {} of '{}' has no neighbour", vertex, mesh->get_name());
            return false;
        }
        slide_vertex.side[0] = m_slide_neighbours[slide_vertex.neighbour_begin];
        m_slide_vertices.push_back(slide_vertex);
        group.vertices.push_back(vertex);
    }
    return true;
}

void Mesh_component_transform::align_slide_loops_world()
{
    if (m_slide_vertices.empty() || (m_scalar_kind != Scalar_edit_kind::edge_slide)) {
        return;
    }
    const Slide_vertex& active    = m_slide_vertices[m_slide_active];
    const glm::vec3     reference = active.side[0] - active.side[1];
    if (glm::dot(reference, reference) < c_rail_epsilon) {
        return;
    }
    for (std::size_t loop = 0, end = m_slide_loop_swapped.size(); loop < end; ++loop) {
        m_slide_loop_swapped[loop] = 0;
        if (loop == active.loop) {
            continue;
        }
        // The loop's vertex nearest to the active one decides the orientation.
        float     best_distance = std::numeric_limits<float>::max();
        glm::vec3 direction{0.0f};
        for (const Slide_vertex& slide_vertex : m_slide_vertices) {
            const glm::vec3 candidate = slide_vertex.side[0] - slide_vertex.side[1];
            if ((slide_vertex.loop != loop) || (glm::dot(candidate, candidate) < c_rail_epsilon)) {
                continue;
            }
            const glm::vec3 offset   = slide_vertex.start_world - active.start_world;
            const float     distance = glm::dot(offset, offset);
            if (distance < best_distance) {
                best_distance = distance;
                direction     = candidate;
            }
        }
        m_slide_loop_swapped[loop] = (glm::dot(direction, reference) < 0.0f) ? 1 : 0;
    }
}

auto Mesh_component_transform::select_active_slide_vertex(const Viewport_scene_view& view, const glm::vec2 position_in_viewport) -> bool
{
    if (!is_scalar_active() || m_slide_vertices.empty()) {
        return false;
    }
    float       best_distance = std::numeric_limits<float>::max();
    std::size_t best_index    = m_slide_vertices.size();
    for (std::size_t index = 0, end = m_slide_vertices.size(); index < end; ++index) {
        const std::optional<glm::vec2> projected = project_point(view, m_slide_vertices[index].start_world);
        if (!projected.has_value()) {
            continue;
        }
        const glm::vec2 offset   = projected.value() - position_in_viewport;
        const float     distance = glm::dot(offset, offset);
        if (distance < best_distance) {
            best_distance = distance;
            best_index    = index;
        }
    }
    if (best_index == m_slide_vertices.size()) {
        return false;
    }
    m_slide_active = best_index;
    if (m_scalar_kind != Scalar_edit_kind::edge_slide) {
        return true;
    }

    // Loops whose projected rail direction opposes the active vertex's swap
    // sides, so parallel loops move together (section 4.6).
    const auto screen_direction = [&view](const Slide_vertex& slide_vertex) -> std::optional<glm::vec2> {
        const std::optional<glm::vec2> a = project_point(view, slide_vertex.start_world + slide_vertex.side[0]);
        const std::optional<glm::vec2> b = project_point(view, slide_vertex.start_world + slide_vertex.side[1]);
        if (!a.has_value() || !b.has_value()) {
            return std::nullopt;
        }
        return a.value() - b.value();
    };
    const Slide_vertex&            active    = m_slide_vertices[m_slide_active];
    const std::optional<glm::vec2> reference = screen_direction(active);
    const std::optional<glm::vec2> origin    = project_point(view, active.start_world);
    if (!reference.has_value() || !origin.has_value() || (glm::dot(reference.value(), reference.value()) < 1e-6f)) {
        align_slide_loops_world();
        return true;
    }
    for (std::size_t loop = 0, end = m_slide_loop_swapped.size(); loop < end; ++loop) {
        m_slide_loop_swapped[loop] = 0;
        if (loop == active.loop) {
            continue;
        }
        float     best = std::numeric_limits<float>::max();
        glm::vec2 direction{0.0f};
        for (const Slide_vertex& slide_vertex : m_slide_vertices) {
            if (slide_vertex.loop != loop) {
                continue;
            }
            const std::optional<glm::vec2> candidate = screen_direction(slide_vertex);
            const std::optional<glm::vec2> projected = project_point(view, slide_vertex.start_world);
            if (!candidate.has_value() || !projected.has_value() || (glm::dot(candidate.value(), candidate.value()) < 1e-6f)) {
                continue;
            }
            const glm::vec2 offset   = projected.value() - origin.value();
            const float     distance = glm::dot(offset, offset);
            if (distance < best) {
                best      = distance;
                direction = candidate.value();
            }
        }
        m_slide_loop_swapped[loop] = (glm::dot(direction, reference.value()) < 0.0f) ? 1 : 0;
    }
    return true;
}

void Mesh_component_transform::pick_vertex_slide_neighbours_world(const glm::vec3& direction)
{
    if ((m_scalar_kind != Scalar_edit_kind::vertex_slide) || (glm::dot(direction, direction) < c_rail_epsilon)) {
        return;
    }
    const glm::vec3 unit_direction = glm::normalize(direction);
    m_slide_neighbours_picked = true;
    for (Slide_vertex& slide_vertex : m_slide_vertices) {
        float best = -std::numeric_limits<float>::max();
        for (std::size_t k = 0; k < slide_vertex.neighbour_count; ++k) {
            const glm::vec3& offset = m_slide_neighbours[slide_vertex.neighbour_begin + k];
            const float      length = glm::length(offset);
            if (length < 1e-6f) {
                continue;
            }
            const float alignment = glm::dot(offset / length, unit_direction);
            if (alignment > best) {
                best                 = alignment;
                slide_vertex.side[0] = offset;
            }
        }
    }
}

void Mesh_component_transform::pick_vertex_slide_neighbours(const Viewport_scene_view& view, const glm::vec2 drag_delta_in_viewport)
{
    if (!is_scalar_active() || (m_scalar_kind != Scalar_edit_kind::vertex_slide) || (glm::dot(drag_delta_in_viewport, drag_delta_in_viewport) < 1e-6f)) {
        return;
    }
    const glm::vec2 unit_delta = glm::normalize(drag_delta_in_viewport);
    m_slide_neighbours_picked = true;
    for (Slide_vertex& slide_vertex : m_slide_vertices) {
        const std::optional<glm::vec2> origin = project_point(view, slide_vertex.start_world);
        if (!origin.has_value()) {
            continue;
        }
        float best = -std::numeric_limits<float>::max();
        for (std::size_t k = 0; k < slide_vertex.neighbour_count; ++k) {
            const glm::vec3&               offset = m_slide_neighbours[slide_vertex.neighbour_begin + k];
            const std::optional<glm::vec2> end    = project_point(view, slide_vertex.start_world + offset);
            if (!end.has_value()) {
                continue;
            }
            const glm::vec2 direction = end.value() - origin.value();
            const float     length    = glm::length(direction);
            if (length < 1e-3f) {
                continue;
            }
            const float alignment = glm::dot(direction / length, unit_delta);
            if (alignment > best) {
                best                 = alignment;
                slide_vertex.side[0] = offset;
            }
        }
    }
}

auto Mesh_component_transform::get_active_slide_screen_frame(const Viewport_scene_view& view, Slide_screen_frame& out) const -> bool
{
    if (!is_scalar_active() || (m_slide_active >= m_slide_vertices.size())) {
        return false;
    }
    const Slide_vertex&            active = m_slide_vertices[m_slide_active];
    const std::optional<glm::vec2> origin = project_point(view, active.start_world);
    if (!origin.has_value()) {
        return false;
    }
    const auto project_side = [&](const glm::vec3& side) -> glm::vec2 {
        if (glm::dot(side, side) < c_rail_epsilon) {
            return origin.value();
        }
        const std::optional<glm::vec2> end = project_point(view, active.start_world + side);
        return end.has_value() ? end.value() : origin.value();
    };
    out.origin = origin.value();
    out.side_a = project_side(active.side[0]);
    out.side_b = (m_scalar_kind == Scalar_edit_kind::edge_slide) ? project_side(active.side[1]) : origin.value();
    return true;
}

auto Mesh_component_transform::factor_from_translation(const glm::vec3& translation) -> float
{
    if ((m_slide_active >= m_slide_vertices.size()) || (m_scalar_kind == Scalar_edit_kind::inset) || (m_scalar_kind == Scalar_edit_kind::bevel)) {
        return 0.0f;
    }
    if (m_scalar_kind == Scalar_edit_kind::vertex_slide) {
        pick_vertex_slide_neighbours_world(translation);
        const glm::vec3& offset = m_slide_vertices[m_slide_active].side[0];
        const float      length_squared = glm::dot(offset, offset);
        return (length_squared > c_rail_epsilon) ? (glm::dot(translation, offset) / length_squared) : 0.0f;
    }
    // Edge slide: the translation projected on the active vertex's rail on the
    // side it points to; dragging the gizmo by exactly a rail gives +1 / -1.
    const Slide_vertex& active = m_slide_vertices[m_slide_active];
    const glm::vec3&    a      = active.side[0];
    const glm::vec3&    b      = active.side[1];
    if (glm::dot(translation, a - b) >= 0.0f) {
        const float length_squared = glm::dot(a, a);
        return (length_squared > c_rail_epsilon) ? (glm::dot(translation, a) / length_squared) : 0.0f;
    }
    const float length_squared = glm::dot(b, b);
    return (length_squared > c_rail_epsilon) ? -(glm::dot(translation, b) / length_squared) : 0.0f;
}

void Mesh_component_transform::apply_scalar(App_context& context, const Scalar_input& input)
{
    if (!is_scalar_active() || (m_slide_active >= m_slide_vertices.size()) || is_geometry_replaced()) {
        return;
    }
    m_last_scalar_input = input;
    if ((m_scalar_kind == Scalar_edit_kind::inset) || (m_scalar_kind == Scalar_edit_kind::bevel)) {
        limit_scalar(m_last_scalar_input);
        apply_inset(context, m_last_scalar_input);
        return;
    }
    const bool edge_slide = (m_scalar_kind == Scalar_edit_kind::edge_slide);
    float      factor     = input.factor;
    if (input.clamp) {
        factor = edge_slide ? std::clamp(factor, -1.0f, 1.0f) : std::clamp(factor, 0.0f, 1.0f);
    }
    // Vertex slide neighbours are re-picked while clamped and frozen once
    // picked when unclamped.
    if (!edge_slide && (input.clamp || !m_slide_neighbours_picked)) {
        pick_vertex_slide_neighbours_world(input.drag_direction_world);
    }

    // Edge slide: the side and the amount along it. Unclamped, the side of the
    // last clamped step is kept and the factor extrapolates along it.
    unsigned int side   = 0;
    float        amount = factor;
    if (edge_slide) {
        if (input.clamp) {
            side              = (factor >= 0.0f) ? 0u : 1u;
            m_slide_last_side = side;
            amount            = std::abs(factor);
        } else {
            side   = m_slide_last_side;
            amount = (side == 0u) ? factor : -factor;
        }
    }
    const bool flipped = input.even && input.flipped;
    const bool moved   = (amount != 0.0f) || flipped;
    if (moved && m_geometry_edits.empty()) {
        fork_shared_groups(context);
        if (is_geometry_replaced()) {
            return; // a group refused
        }
        begin_live_writes(context);
    }
    if (m_geometry_edits.empty()) {
        return; // nothing has moved yet
    }

    // Even: the distance is the factor times the active vertex's rail length
    // on the side (edge slide; the first non-zero rail on that side when the
    // active vertex has none) or its chosen edge length (vertex slide).
    const auto side_of = [&](const Slide_vertex& slide_vertex) -> unsigned int {
        if (!edge_slide) {
            return 0u;
        }
        return (m_slide_loop_swapped[slide_vertex.loop] != 0) ? (1u - side) : side;
    };
    float reference_length = glm::length(m_slide_vertices[m_slide_active].side[side_of(m_slide_vertices[m_slide_active])]);
    if (reference_length < 1e-6f) {
        for (const Slide_vertex& slide_vertex : m_slide_vertices) {
            const float length = glm::length(slide_vertex.side[side_of(slide_vertex)]);
            if (length >= 1e-6f) {
                reference_length = length;
                break;
            }
        }
    }
    const float distance = amount * reference_length;

    for (Group& group : m_groups) {
        const std::shared_ptr<erhe::scene::Mesh> mesh = group.mesh.lock();
        if (!mesh || !group.geometry) {
            continue;
        }
        if (group.before_local.size() != group.vertices.size()) {
            continue;
        }
        const std::unique_lock<std::shared_mutex> content_lock = group.geometry->lock_content_for_edit();
        for (std::size_t i = 0, end = group.vertices.size(); i < end; ++i) {
            const Slide_vertex& slide_vertex = m_slide_vertices[group.slide_offset + i];
            const glm::vec3&    rail         = slide_vertex.side[side_of(slide_vertex)];
            const float         rail_length  = glm::length(rail);
            // The exact captured start position when the vertex does not move
            // (no world round trip, which would perturb it by a float ULP).
            glm::vec3 local_after = group.before_local[i];
            if (moved && (rail_length >= 1e-6f)) {
                const glm::vec3 direction = rail / rail_length;
                glm::vec3       world_after;
                if (!input.even) {
                    world_after = slide_vertex.start_world + (amount * rail);
                } else if (flipped) {
                    world_after = slide_vertex.start_world + rail - (direction * (reference_length - distance));
                } else {
                    world_after = slide_vertex.start_world + (direction * distance);
                }
                local_after = transform_point(group.node_from_world, world_after);
            }
            write_vertex(*group.geometry.get(), group.vertices[i], local_after);
        }
    }
    // At the start position the stored frames come back exactly.
    write_live_state(context, moved ? erhe::geometry::Frame_carry_state::after : erhe::geometry::Frame_carry_state::before);
}

void Mesh_component_transform::apply_inset(App_context& context, const Scalar_input& input)
{
    const bool moved = (input.factor != 0.0f) || (input.depth != 0.0f);
    if (moved) {
        begin_live_writes(context);
    }
    if (m_geometry_edits.empty()) {
        return; // nothing has moved yet
    }
    for (Group& group : m_groups) {
        const std::shared_ptr<erhe::scene::Mesh> mesh = group.mesh.lock();
        if (!mesh || !group.geometry || (group.before_local.size() != group.vertices.size())) {
            continue;
        }
        const std::unique_lock<std::shared_mutex> content_lock = group.geometry->lock_content_for_edit();
        for (std::size_t i = 0, end = group.vertices.size(); i < end; ++i) {
            const std::size_t slide_index = group.slide_offset + i;
            // Mesh-local; the exact start position when nothing moves.
            glm::vec3 local_after = group.before_local[i];
            if (moved) {
                // The order of inset_faces() and bevel_edges(), so that the place is theirs to the bit.
                local_after = (local_after + (input.factor * m_inset_directions[slide_index])) + (input.depth * m_inset_depth_directions[slide_index]);
            }
            write_vertex(*group.geometry.get(), group.vertices[i], local_after);
        }
    }
    write_live_state(context, moved ? erhe::geometry::Frame_carry_state::after : erhe::geometry::Frame_carry_state::before);
}

void Mesh_component_transform::cancel(App_context& context)
{
    if (!m_active) {
        return;
    }
    m_active = false;
    m_scalar = false;
    const bool topology_step = m_has_topology_step;
    m_has_topology_step     = false;
    m_topology_rebuild      = {};
    m_scalar_limit_at_depth = {};
    m_scalar_stop_at_limit  = {};

    revert_live_writes(context);
    // An edit that ran on a copy never wrote the before primitive's vertices; with it back,
    // Mesh_component_selection::is_live() makes the pre-edit selection entry live again.
    for (Group& group : m_groups) {
        group.end_cancelled(context, group.extruded ? &group.extrude_before : group.forked ? &group.fork_before : nullptr);
    }
    // Drop the edit's references (a fork / extrude copy and its primitive) so
    // the dormant selection entry keyed on the copy expires.
    m_groups.clear();
    m_geometry_edits.clear();

    // A topology step switched the mode (loop cut: to edge mode) after its
    // swap, so the pre-step entry was never converted: with the before
    // primitive back, switching to the before mode makes it the selection
    // again.
    if (topology_step && (context.mesh_component_selection != nullptr)) {
        context.mesh_component_selection->set_mode(m_topology_mode_before);
    }
}

void Mesh_component_transform::revert_live_writes(App_context& context)
{
    // The geometries first: they go back whether or not a mesh still shows them.
    for (Geometry_edit& edit : m_geometry_edits) {
        if (edit.is_extruded) {
            continue;
        }
        {
            const std::unique_lock<std::shared_mutex> content_lock = edit.geometry->lock_content_for_edit();
            for (std::size_t i = 0, end = edit.vertices.size(); i < end; ++i) {
                write_vertex(*edit.geometry.get(), edit.vertices[i], edit.before_local[i]);
            }
        }
        write_frames(edit, erhe::geometry::Frame_carry_state::before);
        announce_corners(context, edit);
    }
    for (Group& group : m_groups) {
        if (!group.geometry_edit.has_value() || m_geometry_edits[group.geometry_edit.value()].is_extruded) {
            continue;
        }
        if (group.live_render_shape) {
            group.vertex_writer.write(*context.mesh_memory, *group.geometry.get(), *group.live_render_shape.get());
            // The primitive's box and its per-joint boxes, grown by the drag, go back
            // to what they were at begin(); the bounds notification carries the
            // change to the draw lists (and the shadow map cache's posed bounds).
            erhe::primitive::Buffer_mesh& buffer_mesh = group.live_render_shape->get_mutable_renderable_mesh();
            buffer_mesh.bounding_box = group.before_bounding_box;
            buffer_mesh.joint_bounding_boxes.assign(group.before_joint_bounding_boxes.begin(), group.before_joint_bounding_boxes.end());
        }
        notify_group_bounds(group);
    }
    m_geometry_edits.clear();
    for (Group& group : m_groups) {
        group.geometry_edit.reset();
        group.live_render_shape.reset();
    }
}

auto Mesh_component_transform::has_moved_vertex(const Group& group) const -> bool
{
    if (!group.geometry || (group.before_local.size() != group.vertices.size())) {
        return false;
    }
    const GEO::Mesh& geo_mesh = group.geometry->get_mesh();
    for (std::size_t i = 0, end = group.vertices.size(); i < end; ++i) {
        if (position_of(geo_mesh, group.vertices[i]) != group.before_local[i]) {
            return true;
        }
    }
    return false;
}

auto Mesh_component_transform::count_moved_vertices() const -> std::size_t
{
    std::size_t count = 0;
    for (const Group& group : m_groups) {
        if (!group.geometry || (group.before_local.size() != group.vertices.size())) {
            continue;
        }
        const GEO::Mesh& geo_mesh = group.geometry->get_mesh();
        for (std::size_t i = 0, end = group.vertices.size(); i < end; ++i) {
            if (position_of(geo_mesh, group.vertices[i]) != group.before_local[i]) {
                ++count;
            }
        }
    }
    return count;
}

auto Mesh_component_transform::references_item_host(const erhe::Item_host* const item_host) const -> bool
{
    if (!m_active) {
        return false;
    }
    for (const Group& group : m_groups) {
        const std::shared_ptr<erhe::scene::Mesh> mesh = group.mesh.lock();
        if (mesh && (mesh->get_item_host() == item_host)) {
            return true;
        }
    }
    return false;
}

auto Mesh_component_transform::references_any(const std::unordered_set<const erhe::Item_base*>& items) const -> bool
{
    return m_active && std::any_of(m_groups.begin(), m_groups.end(), [&items](const Group& group) {
        const std::shared_ptr<erhe::scene::Mesh> mesh = group.mesh.lock();
        return !mesh || items.contains(static_cast<const erhe::Item_base*>(mesh.get()));
    });
}

auto Mesh_component_transform::references_geometry(const erhe::scene::Mesh& mesh, const erhe::geometry::Geometry& geometry) const -> bool
{
    return m_active && std::any_of(m_groups.begin(), m_groups.end(), [&mesh, &geometry](const Group& group) {
        return (group.mesh.lock().get() == &mesh) || (group.geometry.get() == &geometry);
    });
}

auto Mesh_component_transform::is_geometry_replaced() const -> bool
{
    return m_active && std::any_of(m_groups.begin(), m_groups.end(), [](const Group& group) { return group.refused || group.is_geometry_replaced(); });
}

void Mesh_component_transform::collect_corrected_texcoords(const Geometry_edit& edit, std::vector<Corner_texcoord_change>& out)
{
    const erhe::geometry::Geometry&        geometry   = *edit.geometry;
    const erhe::geometry::Mesh_attributes& attributes = geometry.get_attributes();
    if (!geometry.has_connectivity()) {
        return;
    }
    const GEO::Mesh& geo_mesh = geometry.get_mesh();
    const erhe::geometry::Attribute_present<GEO::vec2f>* const texcoord_sets[3] = {
        &attributes.corner_texcoord_0,
        &attributes.corner_texcoord_1,
        &attributes.corner_texcoord_2
    };

    m_texcoord_lookup.clear();
    for (std::size_t i = 0, end = edit.vertices.size(); i < end; ++i) {
        m_texcoord_lookup.emplace_back(edit.vertices[i], i);
    }
    std::sort(m_texcoord_lookup.begin(), m_texcoord_lookup.end());
    // The pre-slide position of a vertex: its captured start when it slid.
    const auto before_position = [&](const GEO::index_t vertex) -> glm::vec3 {
        const auto i = std::lower_bound(
            m_texcoord_lookup.begin(), m_texcoord_lookup.end(),
            std::pair<GEO::index_t, std::size_t>{vertex, 0}
        );
        if ((i != m_texcoord_lookup.end()) && (i->first == vertex)) {
            return edit.before_local[i->second];
        }
        return position_of(geo_mesh, vertex);
    };

    for (std::size_t i = 0, end = edit.vertices.size(); i < end; ++i) {
        const GEO::index_t vertex = edit.vertices[i];
        const glm::vec3    after  = position_of(geo_mesh, vertex);
        if (after == edit.before_local[i]) {
            continue;
        }
        for (const GEO::index_t corner : geometry.get_vertex_corners(vertex)) {
            const GEO::index_t facet        = geometry.get_corner_facet(corner);
            const GEO::index_t corner_begin = geo_mesh.facets.corners_begin(facet);
            const GEO::index_t corner_end   = geo_mesh.facets.corners_end(facet);
            const GEO::index_t corner_count = corner_end - corner_begin;
            if (corner_count < 3) {
                continue;
            }

            // The facet's pre-slide polygon in its own plane.
            glm::vec3 normal{0.0f};
            for (GEO::index_t local = 0; local < corner_count; ++local) {
                const glm::vec3 a = before_position(geo_mesh.facet_corners.vertex(corner_begin + local));
                const glm::vec3 b = before_position(geo_mesh.facet_corners.vertex(corner_begin + ((local + 1) % corner_count)));
                normal += glm::cross(a, b);
            }
            if (glm::dot(normal, normal) < 1e-20f) {
                continue;
            }
            normal = glm::normalize(normal);
            const glm::vec3 origin = before_position(geo_mesh.facet_corners.vertex(corner_begin));
            glm::vec3       axis_u = before_position(geo_mesh.facet_corners.vertex(corner_begin + 1)) - origin;
            axis_u -= glm::dot(axis_u, normal) * normal;
            if (glm::dot(axis_u, axis_u) < 1e-20f) {
                axis_u = erhe::math::min_axis<float>(normal);
                axis_u -= glm::dot(axis_u, normal) * normal;
            }
            axis_u = glm::normalize(axis_u);
            const glm::vec3 axis_v = glm::cross(normal, axis_u);
            const auto to_plane = [&](const glm::vec3& p) -> glm::vec2 {
                return glm::vec2{glm::dot(p - origin, axis_u), glm::dot(p - origin, axis_v)};
            };
            m_texcoord_polygon.clear();
            for (GEO::index_t c = corner_begin; c < corner_end; ++c) {
                m_texcoord_polygon.push_back(to_plane(before_position(geo_mesh.facet_corners.vertex(c))));
            }
            if (!mean_value_weights(m_texcoord_polygon, to_plane(after), m_texcoord_weights)) {
                continue;
            }

            for (std::uint32_t set = 0; set < 3; ++set) {
                const erhe::geometry::Attribute_present<GEO::vec2f>& texcoord = *texcoord_sets[set];
                bool complete = true;
                for (GEO::index_t c = corner_begin; c < corner_end; ++c) {
                    if (!texcoord.has(c)) {
                        complete = false;
                        break;
                    }
                }
                if (!complete) {
                    continue;
                }
                glm::vec2 value{0.0f};
                for (GEO::index_t local = 0; local < corner_count; ++local) {
                    const GEO::vec2f t = texcoord.get(corner_begin + local);
                    value += m_texcoord_weights[local] * glm::vec2{t.x, t.y};
                }
                const GEO::vec2f before = texcoord.get(corner);
                if ((value.x != before.x) || (value.y != before.y)) {
                    out.push_back(Corner_texcoord_change{
                        .corner = corner,
                        .set    = set,
                        .after  = value
                    });
                }
            }
        }
    }
}

}
